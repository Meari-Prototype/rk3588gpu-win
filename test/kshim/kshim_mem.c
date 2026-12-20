// kshim_mem.c：池、MDL 与物理页的分配，托管到 ASan 堆。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：TST-HOST-KMD
//
// 池块用宿主 malloc 分配、free 释放：越界与释放后使用由 ASan 报出。每块登记一条记录（地址、大小、标记、分配 API），
// 用例结束时仍未释放的块即泄漏。不要求清零的块（POOL_FLAG_UNINITIALIZED、不带 POOL_ZERO_ALLOCATION 的
// ExAllocatePoolWithTag）填 0xC5，使用未初始化内存的错误每次表现相同。
//
// 物理地址是假的：每个块（池块与页块）从同一段递增的假物理地址空间取一段，页内偏移与宿主地址的页内偏移相同，
// 块与块之间隔一页。MDL 的 PFN 按此填写，MmMapLockedPagesSpecifyCache 按 PFN 找回宿主地址。页块
// （MmAllocatePagesForMdlEx）没有系统映射时整块毒化：解除映射后仍经旧地址访问，ASan 报 use-after-poison。
//
// 锁页：MmProbeAndLockPages 给覆盖到的块加一个锁引用（页由 VidMm 持有，驱动锁住它们之后 VidMm 不得归还），
// MmUnlockPages 减一个。仍有锁引用时 MmFreePagesFromMdl 不释放宿主内存、不销账，只标待释放并把页毒化（VidMm
// 那一侧此后访问即 use-after-poison），最后一个解锁把它真正 _aligned_free。经锁住的 MDL 建映射时按需解除毒化，
// 解除映射后再毒化。MDL 带 MDL_PAGES_LOCKED 却没有 kshim 的锁引用、又不是 MmAllocatePagesForMdlEx 给的 MDL、
// 也没有 MDL_SOURCE_IS_NONPAGED_POOL 时，映射按 Driver Verifier 0xC4 参数 0x85 报违例。
//
// 分页池：单线程且 IRQL >= DISPATCH_LEVEL 期间（kshim_sync.c 在 IRQL 跨过 DISPATCH_LEVEL 时通知）毒化全部分页池块，
// 在 DISPATCH_LEVEL 访问分页池即 ASan 报 use-after-poison；有工作线程存活时不毒化（毒化对全部线程生效，会误报）。
#include "kshim.h"
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __SANITIZE_ADDRESS__
#include <sanitizer/asan_interface.h>
#define KSHIM_POISON(p, n)   __asan_poison_memory_region((p), (n))
#define KSHIM_UNPOISON(p, n) __asan_unpoison_memory_region((p), (n))
#else
#define KSHIM_POISON(p, n)   ((void)(p), (void)(n))   // 不开 ASan 时什么也不做；引用参数免得只为毒化而算的变量报 C4189
#define KSHIM_UNPOISON(p, n) ((void)(p), (void)(n))
#endif

#define KSHIM_FILL       0xC5            // 未清零分配的填充值
#define KSHIM_PA_START   0x10000000ull   // 假物理地址空间的起点（256 MiB），每个用例从这里重新分配
#define TAG_MDL          ' ldM'          // 内存中依次为 "Mdl "，与系统给 MDL 的池标记相同
#define TAG_PHYS         'hPmM'          // "MmPh"：MmGetPhysicalMemoryRanges 返回的表

enum { BK_POOL = 1, BK_MDL, BK_PAGES };

typedef struct {
  PUCHAR Va;
  SIZE_T Size;
  ULONG64 Pa;         // Va 对应的假物理地址
  ULONG Tag;
  ULONG Seq;          // 本用例内第几次分配
  UCHAR Kind;
  BOOLEAN Paged;
  BOOLEAN Poisoned;   // 页块：没有系统映射，已毒化
  KIRQL Irql;         // 分配时的 IRQL
  LONG Maps;          // 页块：当前的系统映射数
  LONG Locks;         // 锁住这块的 MDL 数（MmProbeAndLockPages 加、MmUnlockPages 减）
  BOOLEAN HoldsLock;  // MDL 块：这个 MDL 自己持有一个锁引用（同一页可以被几个 MDL 各锁一次，释放与解锁按 MDL 核对）
  BOOLEAN FreePending; // 页块：MmFreePagesFromMdl 时仍锁着，等最后一个解锁再释放宿主内存
  MEMORY_CACHING_TYPE Cache; // 页块：MmAllocatePagesForMdlEx 给的缓存类型（页"已有的类型"）
  PMDL Owner;         // 页块：描述它的 MDL
  const char *Api;
} KSHIM_BLOCK;

static KSHIM_BLOCK *g_blocks;
static ULONG g_nblocks, g_cap;
static ULONG g_seq;
static ULONG64 g_pa_next = KSHIM_PA_START;
static ULONG g_fail_at, g_alloc_calls, g_injected;
static BOOLEAN g_guard = TRUE, g_poisoned;
static ULONG g_mdl_allocs;      // 本用例建过多少个 MDL（IoAllocateMdl 与 MmAllocatePagesForMdlEx 各算一次）
// 缓存维护与映射属性的观测（本用例；kshim_mem_reset 清零）。kshim 不模拟缓存，只记驱动做了什么，供用例断言。
static ULONG g_dc_calls;        // KeInvalidateRangeAllCaches 的调用次数
static ULONG g_flush_calls;     // KeFlushIoBuffers 的调用次数（驱动自己的页做缓存写回时用它）
static PVOID g_dc_va;           // 最近一次的 VA 与长度
static ULONG g_dc_bytes;
static ULONG64 g_dc_pa;         // 最近一次那时 VA 换算到的假物理地址（不是 kshim 的内存为 0）
static ULONG g_cache_mismatch;  // 映射页块时请求的缓存类型与页分配时的类型不同的次数

static const char *TagStr(ULONG Tag, char *Buf)
{
  for (int i = 0; i < 4; i++) {
    char c = (char)((Tag >> (8 * i)) & 0xFF);
    Buf[i] = c >= 0x20 && c < 0x7F ? c : '.';
  }
  Buf[4] = 0;
  return Buf;
}

// 登记一块，分配假物理地址。调用方持有全局锁。
static KSHIM_BLOCK *Track(PUCHAR Va, SIZE_T Size, ULONG Tag, UCHAR Kind, BOOLEAN Paged, ULONG64 Pa, const char *Api)
{
  if (g_nblocks == g_cap) {
    ULONG cap = g_cap ? g_cap * 2 : 256;
    KSHIM_BLOCK *nb = (KSHIM_BLOCK *)realloc(g_blocks, cap * sizeof *nb);
    if (!nb) kshim_fail("LEAK", "kshim bookkeeping: out of host memory tracking %lu blocks", g_nblocks);
    g_blocks = nb;
    g_cap = cap;
  }
  KSHIM_BLOCK *b = &g_blocks[g_nblocks++];
  RtlZeroMemory(b, sizeof *b);
  b->Va = Va;
  b->Size = Size;
  b->Tag = Tag;
  b->Kind = Kind;
  b->Paged = Paged;
  b->Seq = ++g_seq;
  b->Irql = KeGetCurrentIrql();
  b->Api = Api;
  if (Pa) b->Pa = Pa;
  else {
    b->Pa = g_pa_next + BYTE_OFFSET(Va);
    g_pa_next += ((ULONG64)ADDRESS_AND_SIZE_TO_SPAN_PAGES(Va, Size ? Size : 1) + 1) * PAGE_SIZE;
  }
  return b;
}

static LONG FindExact(const VOID *Va)
{
  for (LONG i = (LONG)g_nblocks - 1; i >= 0; i--) if (g_blocks[i].Va == Va && g_blocks[i].Kind != BK_PAGES) return i;
  return -1;
}

static LONG FindContaining(const VOID *Va)
{
  for (LONG i = (LONG)g_nblocks - 1; i >= 0; i--) {
    const KSHIM_BLOCK *b = &g_blocks[i];
    if ((const UCHAR *)Va >= b->Va && (const UCHAR *)Va < b->Va + (b->Size ? b->Size : 1)) return i;
  }
  return -1;
}

static VOID Untrack(LONG I)
{
  g_blocks[I] = g_blocks[--g_nblocks];
}

static LONG LockedBlock(PMDL Mdl);   // 见下：池块释放与映射都要核对 kshim 记的锁引用
static BOOLEAN MdlHoldsLock(PMDL Mdl);

BOOLEAN kshim_alloc_should_fail(VOID)
{
  BOOLEAN fail = FALSE;
  kshim_big_lock();
  if (g_fail_at && ++g_alloc_calls == g_fail_at) {
    fail = TRUE;
    g_fail_at = 0;
    g_injected++;
  }
  kshim_big_unlock();
  return fail;
}

VOID kshim_fail_alloc_at(ULONG N)
{
  kshim_big_lock();
  g_alloc_calls = 0;
  g_fail_at = N;
  kshim_big_unlock();
}

ULONG kshim_alloc_failures(VOID) { return g_injected; }
ULONG kshim_mem_outstanding(VOID) { return g_nblocks; }

// 本用例到目前为止建过多少个 MDL（含 MmAllocatePagesForMdlEx 内部那个）。用来断言某条路径"一个 MDL 都没建"。
ULONG kshim_mem_mdls(VOID)
{
  ULONG n;
  kshim_big_lock();
  n = g_mdl_allocs;
  kshim_big_unlock();
  return n;
}

static PVOID PoolAlloc(SIZE_T Size, ULONG Tag, BOOLEAN Paged, BOOLEAN Zero, UCHAR Kind, const char *Api)
{
  if (kshim_alloc_should_fail()) return NULL;
  PUCHAR p = (PUCHAR)malloc(Size ? Size : 1);
  if (!p) kshim_fail("LEAK", "%s: host malloc(%Iu) failed", Api, Size);
  memset(p, Zero ? 0 : KSHIM_FILL, Size);
  kshim_big_lock();
  Track(p, Size, Tag, Kind, Paged, 0, Api);
  kshim_big_unlock();
  return p;
}

// 释放池块（含 MDL 与内部对象）。不是 kshim 记录中的块时交给 free：二次释放、释放非堆地址由 ASan 报出。
static VOID PoolFree(PVOID P, ULONG Tag, const char *Api)
{
  char t1[5], t2[5];
  if (!P) kshim_fail("VERIFIER", "pool free: %s(NULL)", Api);
  kshim_big_lock();
  LONG i = FindExact(P);
  if (i < 0) {
    kshim_big_unlock();
    free(P);
    kshim_fail("VERIFIER", "pool free: %s(%p): not an outstanding pool block (double free or foreign pointer)", Api, P);
  }
  KSHIM_BLOCK b = g_blocks[i];
  kshim_big_unlock();
  kshim_require_irql(b.Paged ? "ExFreePoolWithTag(paged pool)" : Api, b.Paged ? APC_LEVEL : DISPATCH_LEVEL);
  if (Tag && Tag != b.Tag) {
    kshim_fail("VERIFIER", "pool tag: %s(%p, '%s') but block #%lu was allocated by %s with tag '%s'", Api, P, TagStr(Tag, t1), b.Seq,
      b.Api, TagStr(b.Tag, t2));
  }
  if (b.Kind == BK_MDL) {
    PMDL m = (PMDL)P;
    if (m->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA) {
      kshim_fail("VERIFIER", "MDL: %s frees MDL %p still mapped at %p (MmUnmapLockedPages missing)", Api, m, m->MappedSystemVa);
    }
    kshim_big_lock();
    for (ULONG k = 0; k < g_nblocks; k++) {
      if (g_blocks[k].Kind == BK_PAGES && g_blocks[k].Owner == m) {
        kshim_fail("VERIFIER", "MDL: %s frees MDL %p whose %Iu bytes of pages were not freed (MmFreePagesFromMdl missing)", Api, m, g_blocks[k].Size);
      }
    }
    // 驱动可能自己清掉 MDL_PAGES_LOCKED：锁引用是 kshim 按 MDL 记的，清旗标拦不住它。按这个 MDL 自己核对——同一页
    // 可以被别的 MDL 锁着（几条排队记录锁同一张表页），那不是这个 MDL 漏了解锁。
    BOOLEAN locked = MdlHoldsLock(m);
    kshim_big_unlock();
    if (m->MdlFlags & MDL_PAGES_LOCKED) kshim_fail("VERIFIER", "MDL: %s frees MDL %p whose pages are still locked (MmUnlockPages missing)", Api, m);
    if (locked) kshim_fail("VERIFIER", "MDL: %s frees MDL %p whose pages kshim still has locked (MmUnlockPages missing)", Api, m);
  }
  kshim_sync_on_free(P, b.Size, Api);
  kshim_sched_on_free(P, b.Size, Api);
  kshim_big_lock();
  i = FindExact(P);
  if (i >= 0) Untrack(i);
  kshim_big_unlock();
  free(P);
}

PVOID kshim_mem_alloc_tracked(SIZE_T Size, ULONG Tag, const char *Api) { return PoolAlloc(Size, Tag, FALSE, TRUE, BK_POOL, Api); }
VOID kshim_mem_free_tracked(PVOID P, const char *Api) { PoolFree(P, 0, Api); }

// ---- 池 ----
PVOID ExAllocatePool2(POOL_FLAGS Flags, SIZE_T NumberOfBytes, ULONG Tag)
{
  POOL_FLAGS type = Flags & (POOL_FLAG_PAGED | POOL_FLAG_NON_PAGED | POOL_FLAG_NON_PAGED_EXECUTE);
  if (type != POOL_FLAG_PAGED && type != POOL_FLAG_NON_PAGED && type != POOL_FLAG_NON_PAGED_EXECUTE) {
    kshim_fail("VERIFIER", "pool flags: ExAllocatePool2 flags 0x%llx must contain exactly one of POOL_FLAG_PAGED, POOL_FLAG_NON_PAGED, "
      "POOL_FLAG_NON_PAGED_EXECUTE", (ULONG64)Flags);
  }
  if (!Tag) kshim_fail("VERIFIER", "pool tag: ExAllocatePool2(flags 0x%llx, %Iu bytes) with tag 0", (ULONG64)Flags, NumberOfBytes);
  BOOLEAN paged = type == POOL_FLAG_PAGED;
  kshim_require_irql(paged ? "ExAllocatePool2(POOL_FLAG_PAGED)" : "ExAllocatePool2", paged ? APC_LEVEL : DISPATCH_LEVEL);
  return PoolAlloc(NumberOfBytes, Tag, paged, !(Flags & POOL_FLAG_UNINITIALIZED), BK_POOL, "ExAllocatePool2");
}

PVOID ExAllocatePoolWithTag(POOL_TYPE PoolType, SIZE_T NumberOfBytes, ULONG Tag)
{
  // POOL_TYPE 的第 0 位为分页池（PagedPool、PagedPoolCacheAligned、PagedPoolSession）；第 1 位为已废弃的 MustSucceed；
  // POOL_ZERO_ALLOCATION 要求清零（wdm.h 的内联函数 ExAllocatePoolZero 就是带上它调用本函数）。
  if (PoolType & 2) kshim_fail("VERIFIER", "pool type: ExAllocatePoolWithTag with must-succeed pool type 0x%x", (unsigned)PoolType);
  BOOLEAN paged = (PoolType & 1) != 0;
  kshim_require_irql(paged ? "ExAllocatePoolWithTag(PagedPool)" : "ExAllocatePoolWithTag", paged ? APC_LEVEL : DISPATCH_LEVEL);
  return PoolAlloc(NumberOfBytes, Tag, paged, (PoolType & POOL_ZERO_ALLOCATION) != 0, BK_POOL, "ExAllocatePoolWithTag");
}

VOID ExFreePoolWithTag(PVOID P, ULONG Tag) { PoolFree(P, Tag, "ExFreePoolWithTag"); }

// ---- MDL ----
PMDL IoAllocateMdl(PVOID VirtualAddress, ULONG Length, BOOLEAN SecondaryBuffer, BOOLEAN ChargeQuota, PIRP Irp)
{
  UNREFERENCED_PARAMETER(ChargeQuota);
  kshim_require_irql("IoAllocateMdl", DISPATCH_LEVEL);
  if (SecondaryBuffer || Irp) kshim_fail("VERIFIER", "unsupported: IoAllocateMdl with an IRP (SecondaryBuffer %u, Irp %p)", SecondaryBuffer, Irp);
  SIZE_T pages = ADDRESS_AND_SIZE_TO_SPAN_PAGES(VirtualAddress, Length);
  PMDL m = (PMDL)PoolAlloc(sizeof(MDL) + pages * sizeof(PFN_NUMBER), TAG_MDL, FALSE, TRUE, BK_MDL, "IoAllocateMdl");
  g_mdl_allocs++;
  if (m) {
    MmInitializeMdl(m, VirtualAddress, Length);
    // 系统的 IoAllocateMdl 初始化 MDL 头之后按来处置分配类标志（从定长后备表取时置 MDL_ALLOCATED_FIXED_SIZE），IoFreeMdl
    // 按它决定还到哪里。kshim 一律置上，IoFreeMdl 核对它还在：驱动在 IoAllocateMdl 之后又 MmInitializeMdl 会把 MdlFlags
    // 清零（km/wdm.h 的 MmInitializeMdl），系统上就是把 MDL 还错地方。
    m->MdlFlags |= MDL_ALLOCATED_FIXED_SIZE;
  }
  return m;
}

VOID IoFreeMdl(PMDL Mdl)
{
  kshim_require_irql("IoFreeMdl", DISPATCH_LEVEL);
  if (Mdl && !(Mdl->MdlFlags & MDL_ALLOCATED_FIXED_SIZE)) {
    kshim_fail("VERIFIER", "MDL: IoFreeMdl(%p): MDL_ALLOCATED_FIXED_SIZE set by IoAllocateMdl is gone (MmInitializeMdl after IoAllocateMdl "
      "clears MdlFlags; IoFreeMdl then returns the MDL to the wrong allocator)", Mdl);
  }
  PoolFree(Mdl, 0, "IoFreeMdl");
}

// 按块的假物理地址填 MDL 的 PFN 数组。调用方持有全局锁，且已核对 MDL 描述的范围在块内。
static VOID FillPfns(PMDL Mdl, const KSHIM_BLOCK *B)
{
  PPFN_NUMBER pfn = MmGetMdlPfnArray(Mdl);
  ULONG pages = ADDRESS_AND_SIZE_TO_SPAN_PAGES(MmGetMdlVirtualAddress(Mdl), Mdl->ByteCount);
  for (ULONG k = 0; k < pages; k++) {
    LONG_PTR off = (PUCHAR)Mdl->StartVa + (SIZE_T)k * PAGE_SIZE - B->Va;
    pfn[k] = (PFN_NUMBER)((B->Pa + off) >> PAGE_SHIFT);
  }
}

// MDL 描述的范围所在的块：须整段落在一块内，页块须有系统映射（没有映射时该虚拟地址无效）。没有时返回 -1。
static LONG MdlBlock(PMDL Mdl)
{
  PUCHAR va = (PUCHAR)MmGetMdlVirtualAddress(Mdl);
  LONG i = FindContaining(va);
  if (i < 0 || (g_blocks[i].Kind == BK_PAGES && g_blocks[i].Poisoned) || va + Mdl->ByteCount > g_blocks[i].Va + g_blocks[i].Size) return -1;
  return i;
}

// MDL 由 MmAllocatePagesForMdlEx 给出：按文档它的页已锁好、可以直接映射，也由 MmFreePagesFromMdl 归还。
// 调用方持有全局锁。
static BOOLEAN MdlFromPagesAlloc(PMDL Mdl)
{
  LONG i = FindExact(Mdl);
  return i >= 0 && g_blocks[i].Kind == BK_MDL && strcmp(g_blocks[i].Api, "MmAllocatePagesForMdlEx") == 0;
}

// 该 MDL 描述的一段所覆盖的块仍有锁引用时的块序号（MDL 的旗标驱动可以自己改，锁引用改不了）；否则 -1。
// 锁引用可能属于别的 MDL（建映射时 Verifier 看的是页锁没锁住，按块判正合适）。调用方持有全局锁。
static LONG LockedBlock(PMDL Mdl)
{
  LONG i = FindContaining(MmGetMdlVirtualAddress(Mdl));
  return i >= 0 && g_blocks[i].Locks > 0 ? i : -1;
}

// 这个 MDL 自己持有锁引用（MmProbeAndLockPages 记、MmUnlockPages 清）。kshim 没记账的 MDL（不是 IoAllocateMdl /
// MmAllocatePagesForMdlEx 给的）退回按块判。调用方持有全局锁。
static BOOLEAN MdlHoldsLock(PMDL Mdl)
{
  LONG own = FindExact(Mdl);
  if (own >= 0 && g_blocks[own].Kind == BK_MDL) return g_blocks[own].HoldsLock;
  return LockedBlock(Mdl) >= 0;
}

VOID MmBuildMdlForNonPagedPool(PMDL Mdl)
{
  kshim_require_irql("MmBuildMdlForNonPagedPool", DISPATCH_LEVEL);
  PUCHAR va = (PUCHAR)MmGetMdlVirtualAddress(Mdl);
  kshim_big_lock();
  LONG i = MdlBlock(Mdl);
  if (i < 0 || g_blocks[i].Kind == BK_PAGES || g_blocks[i].Paged) {
    kshim_fail("VERIFIER", "MDL: MmBuildMdlForNonPagedPool(%p) describes %p..%p, which is not inside one nonpaged pool block", Mdl, va,
      va + Mdl->ByteCount);
  }
  FillPfns(Mdl, &g_blocks[i]);
  kshim_big_unlock();
  Mdl->MappedSystemVa = va;
  Mdl->MdlFlags |= MDL_SOURCE_IS_NONPAGED_POOL;
}

// 地址无效（不在 kshim 的块内、已释放、页没有映射）时与内核相同抛出 STATUS_ACCESS_VIOLATION，驱动以 __try/__except 接住。
VOID MmProbeAndLockPages(PMDL MemoryDescriptorList, KPROCESSOR_MODE AccessMode, LOCK_OPERATION Operation)
{
  UNREFERENCED_PARAMETER(Operation);
  PMDL m = MemoryDescriptorList;
  kshim_big_lock();
  LONG i = MdlBlock(m);
  BOOLEAN pageable = i >= 0 && g_blocks[i].Paged;
  kshim_big_unlock();
  kshim_require_irql(AccessMode == UserMode || pageable ? "MmProbeAndLockPages(pageable)" : "MmProbeAndLockPages",
    AccessMode == UserMode || pageable ? APC_LEVEL : DISPATCH_LEVEL);
  if (m->MdlFlags & MDL_PAGES_LOCKED) kshim_fail("VERIFIER", "MDL: MmProbeAndLockPages(%p): the pages are already locked", m);
  if (i < 0) kshim_os_raise((unsigned long)STATUS_ACCESS_VIOLATION);
  kshim_big_lock();
  i = MdlBlock(m);
  if (i >= 0) {
    FillPfns(m, &g_blocks[i]);
    g_blocks[i].Locks++;   // 页由 VidMm 持有：锁着期间 MmFreePagesFromMdl 不得归还
    LONG own = FindExact(m);
    if (own >= 0 && g_blocks[own].Kind == BK_MDL) g_blocks[own].HoldsLock = TRUE;
  }
  kshim_big_unlock();
  m->MdlFlags |= MDL_PAGES_LOCKED;
}

VOID MmUnlockPages(PMDL MemoryDescriptorList)
{
  PMDL m = MemoryDescriptorList;
  PUCHAR dead = NULL;   // 最后一个锁引用释放掉的页块宿主内存
  SIZE_T bytes = 0;
  kshim_require_irql("MmUnlockPages", DISPATCH_LEVEL);
  if (!(m->MdlFlags & MDL_PAGES_LOCKED)) kshim_fail("VERIFIER", "MDL: MmUnlockPages(%p): the pages are not locked", m);
  if (m->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA) kshim_fail("VERIFIER", "MDL: MmUnlockPages(%p) while still mapped at %p (MmUnmapLockedPages first)", m, m->MappedSystemVa);
  m->MdlFlags &= ~MDL_PAGES_LOCKED;
  kshim_big_lock();
  LONG own = FindExact(m);
  BOOLEAN tracked = own >= 0 && g_blocks[own].Kind == BK_MDL;
  LONG i = (!tracked || g_blocks[own].HoldsLock) ? LockedBlock(m) : -1;   // 只解这个 MDL 自己的那一个锁引用
  if (tracked) g_blocks[own].HoldsLock = FALSE;
  if (i < 0) {
    // MmAllocatePagesForMdlEx 的 MDL 由 kshim 自己置了 MDL_PAGES_LOCKED，它的页由 MmFreePagesFromMdl 归还；
    // 其余没有锁引用的 MDL 是驱动借了标志（或页已被释放），与"没锁过就解锁"同样报出。
    BOOLEAN fromPages = MdlFromPagesAlloc(m);
    kshim_big_unlock();
    if (!fromPages) {
      kshim_fail("VERIFIER", "MDL: MmUnlockPages(%p): kshim holds no lock for the pages it describes (MmProbeAndLockPages missing, "
        "or the pages were already freed)", m);
    }
    return;
  }
  if (--g_blocks[i].Locks == 0 && g_blocks[i].FreePending) {
    dead = g_blocks[i].Va;
    bytes = g_blocks[i].Size;
    Untrack(i);
  }
  kshim_big_unlock();
  if (dead) {   // 最后一个锁引用：MmFreePagesFromMdl 记下的宿主内存现在才真正归还
    KSHIM_UNPOISON(dead, bytes);
    _aligned_free(dead);
  }
}

PMDL MmAllocatePagesForMdlEx(PHYSICAL_ADDRESS LowAddress, PHYSICAL_ADDRESS HighAddress, PHYSICAL_ADDRESS SkipBytes, SIZE_T TotalBytes,
  MEMORY_CACHING_TYPE CacheType, ULONG Flags)
{
  UNREFERENCED_PARAMETER(SkipBytes);
  kshim_require_irql("MmAllocatePagesForMdlEx", APC_LEVEL);
  if (!TotalBytes || kshim_alloc_should_fail()) return NULL;
  SIZE_T bytes = ROUND_TO_PAGES(TotalBytes);
  ULONG pages = (ULONG)(bytes >> PAGE_SHIFT);
  kshim_big_lock();
  ULONG64 pa = (ULONG64)LowAddress.QuadPart > g_pa_next ? ((ULONG64)LowAddress.QuadPart + PAGE_SIZE - 1) & ~(ULONG64)(PAGE_SIZE - 1) : g_pa_next;
  if (pa + bytes - 1 > (ULONG64)HighAddress.QuadPart) {
    kshim_big_unlock();
    printf("kshim: MmAllocatePagesForMdlEx(%Iu bytes, PA 0x%llx..0x%llx) -> NULL: the fake physical space is used up to 0x%llx\n", TotalBytes,
      LowAddress.QuadPart, HighAddress.QuadPart, g_pa_next);
    return NULL;
  }
  g_pa_next = pa + bytes + PAGE_SIZE;
  kshim_big_unlock();
  PUCHAR buf = (PUCHAR)_aligned_malloc(bytes, PAGE_SIZE);
  if (!buf) kshim_fail("LEAK", "MmAllocatePagesForMdlEx: host _aligned_malloc(%Iu) failed", bytes);
  memset(buf, (Flags & MM_DONT_ZERO_ALLOCATION) ? KSHIM_FILL : 0, bytes);
  PMDL m = (PMDL)malloc(sizeof(MDL) + pages * sizeof(PFN_NUMBER));
  if (!m) kshim_fail("LEAK", "MmAllocatePagesForMdlEx: host malloc failed");
  MmInitializeMdl(m, NULL, bytes);
  m->MdlFlags = MDL_PAGES_LOCKED;
  PPFN_NUMBER pfn = MmGetMdlPfnArray(m);
  for (ULONG k = 0; k < pages; k++) pfn[k] = (PFN_NUMBER)((pa >> PAGE_SHIFT) + k);
  KSHIM_POISON(buf, bytes);
  kshim_big_lock();
  // MDL 本身是池块（调用方以 ExFreePool 释放），页另记一块。
  Track((PUCHAR)m, sizeof(MDL) + pages * sizeof(PFN_NUMBER), TAG_MDL, BK_MDL, FALSE, 0, "MmAllocatePagesForMdlEx");
  KSHIM_BLOCK *b = Track(buf, bytes, TAG_MDL, BK_PAGES, FALSE, pa, "MmAllocatePagesForMdlEx");
  b->Owner = m;
  b->Cache = CacheType;
  b->Poisoned = TRUE;
  kshim_big_unlock();
  return m;
}

VOID MmFreePagesFromMdl(PMDL MemoryDescriptorList)
{
  kshim_require_irql("MmFreePagesFromMdl", DISPATCH_LEVEL);
  kshim_big_lock();
  LONG i = -1;
  for (ULONG k = 0; k < g_nblocks && i < 0; k++) if (g_blocks[k].Kind == BK_PAGES && g_blocks[k].Owner == MemoryDescriptorList) i = (LONG)k;
  if (i < 0) kshim_fail("VERIFIER", "MDL: MmFreePagesFromMdl(%p): the MDL holds no pages from MmAllocatePagesForMdlEx (freed twice?)", MemoryDescriptorList);
  // 仍有映射时由锁引用保证它继续有效（到期在 MmUnmapLockedPages 里毒化）；没锁住的映射就是漏了 MmUnmapLockedPages
  if (g_blocks[i].Maps && !g_blocks[i].Locks) {
    kshim_fail("VERIFIER", "MDL: MmFreePagesFromMdl(%p) while its pages are still mapped at %p (MmUnmapLockedPages missing)",
      MemoryDescriptorList, MemoryDescriptorList->MappedSystemVa);
  }
  MemoryDescriptorList->MdlFlags &= ~MDL_PAGES_LOCKED;   // 页已归还（或已记待释放），MDL 本身随后由调用方 ExFreePool
  if (g_blocks[i].Locks) {
    // 页仍被锁着：VidMm 这一侧的归还只记账，宿主内存留到最后一个 MmUnlockPages。此后经 VidMm 的原地址访问即
    // use-after-poison，而经锁住的 MDL 建映射时按需解除毒化，页在那里仍然可读写。
    g_blocks[i].FreePending = TRUE;
    g_blocks[i].Owner = NULL;   // 页不再属于这个 MDL：调用方 ExFreePool 它时不该报"页未归还"
    if (!g_blocks[i].Maps) {
      KSHIM_POISON(g_blocks[i].Va, g_blocks[i].Size);
      g_blocks[i].Poisoned = TRUE;
    }
    kshim_big_unlock();
    return;
  }
  PUCHAR buf = g_blocks[i].Va;
  SIZE_T size = g_blocks[i].Size;
  Untrack(i);
  kshim_big_unlock();
  KSHIM_UNPOISON(buf, size);
  _aligned_free(buf);
}

// 只支持系统映射（KernelMode），PFN 须落在同一块里且连续（kshim 分配的页总是如此）。
// CacheType：系统在页已有类型时忽略它（MmAllocatePagesForMdl 分出的页没有类型，例外）。kshim 不改映射的属性，只按
// 最坏情形（落到例外、请求值生效）把"请求与页分配时的类型不同"计进 g_cache_mismatch——那会形成属性不同的别名。
PVOID MmMapLockedPagesSpecifyCache(PMDL MemoryDescriptorList, KPROCESSOR_MODE AccessMode, MEMORY_CACHING_TYPE CacheType,
  PVOID RequestedAddress, ULONG BugCheckOnFailure, ULONG Priority)
{
  UNREFERENCED_PARAMETER(RequestedAddress);
  UNREFERENCED_PARAMETER(Priority);
  PMDL m = MemoryDescriptorList;
  if (AccessMode != KernelMode) kshim_fail("VERIFIER", "unsupported: MmMapLockedPagesSpecifyCache(%p) with UserMode", m);
  kshim_require_irql("MmMapLockedPagesSpecifyCache", DISPATCH_LEVEL);
  if (m->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA) kshim_fail("VERIFIER", "MDL: MmMapLockedPagesSpecifyCache(%p): already mapped at %p", m, m->MappedSystemVa);
  // Driver Verifier 0xC4 参数 0x85：页没锁住就建映射，锁不保证物理页还在，映射随即悬空。MmAllocatePagesForMdlEx
  // 给出的 MDL（页由系统分配并已锁好）与非分页池的 MDL（MDL_SOURCE_IS_NONPAGED_POOL，映射就是池地址）除外。
  if ((m->MdlFlags & MDL_PAGES_LOCKED) && !(m->MdlFlags & MDL_SOURCE_IS_NONPAGED_POOL)) {
    kshim_big_lock();
    BOOLEAN fromPages = MdlFromPagesAlloc(m);
    BOOLEAN locked = LockedBlock(m) >= 0;
    kshim_big_unlock();
    if (!fromPages && !locked) {
      kshim_fail("VERIFIER", "MDL: MmMapLockedPages called to map, but the caller hasn't locked down the MDL pages: MDL %p (%lu bytes "
        "at %p) has MDL_PAGES_LOCKED without MmProbeAndLockPages (verifier 0xC4/0x85)", m, (unsigned long)m->ByteCount, MmGetMdlVirtualAddress(m));
    }
  }
  if (kshim_alloc_should_fail()) {
    if (BugCheckOnFailure) kshim_fail("VERIFIER", "bugcheck: MmMapLockedPagesSpecifyCache(%p) failed with BugCheckOnFailure", m);
    return NULL;
  }
  PPFN_NUMBER pfn = MmGetMdlPfnArray(m);
  ULONG pages = ADDRESS_AND_SIZE_TO_SPAN_PAGES(MmGetMdlVirtualAddress(m), m->ByteCount);
  ULONG64 pa0 = (ULONG64)pfn[0] << PAGE_SHIFT;
  kshim_big_lock();
  LONG i = -1;
  for (ULONG k = 0; k < g_nblocks && i < 0; k++) {
    const KSHIM_BLOCK *b = &g_blocks[k];
    ULONG64 base = b->Pa & ~(ULONG64)(PAGE_SIZE - 1);
    if (pa0 >= base && pa0 + (ULONG64)pages * PAGE_SIZE <= base + (ULONG64)ADDRESS_AND_SIZE_TO_SPAN_PAGES(b->Va, b->Size) * PAGE_SIZE) i = (LONG)k;
  }
  if (i < 0) kshim_fail("VERIFIER", "MDL: MmMapLockedPagesSpecifyCache(%p): PFN 0x%llx..+%lu pages is not memory kshim allocated", m, (ULONG64)pfn[0], pages);
  for (ULONG k = 1; k < pages; k++) {
    if (pfn[k] != pfn[0] + k) kshim_fail("VERIFIER", "unsupported: MDL %p page %lu has PFN 0x%llx; kshim maps only contiguous PFNs", m, k, (ULONG64)pfn[k]);
  }
  KSHIM_BLOCK *b = &g_blocks[i];
  PUCHAR va = b->Va + (LONG_PTR)(pa0 - b->Pa) + m->ByteOffset;
  if (b->Kind == BK_PAGES && CacheType != b->Cache) g_cache_mismatch++;
  if (b->Kind == BK_PAGES && b->Maps++ == 0 && b->Poisoned) {
    KSHIM_UNPOISON(b->Va, b->Size);
    b->Poisoned = FALSE;
  }
  kshim_big_unlock();
  m->MappedSystemVa = va;
  m->MdlFlags |= MDL_MAPPED_TO_SYSTEM_VA;
  return va;
}

VOID MmUnmapLockedPages(PVOID BaseAddress, PMDL MemoryDescriptorList)
{
  PMDL m = MemoryDescriptorList;
  kshim_require_irql("MmUnmapLockedPages", DISPATCH_LEVEL);
  if (!(m->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA) || m->MappedSystemVa != BaseAddress) {
    kshim_fail("VERIFIER", "MDL: MmUnmapLockedPages(%p, MDL %p): the MDL is %s %p", BaseAddress, m,
      (m->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA) ? "mapped at" : "not mapped; last address", m->MappedSystemVa);
  }
  m->MdlFlags &= ~MDL_MAPPED_TO_SYSTEM_VA;
  kshim_big_lock();
  LONG i = FindContaining(BaseAddress);
  if (i >= 0 && g_blocks[i].Kind == BK_PAGES && --g_blocks[i].Maps == 0) {
    KSHIM_POISON(g_blocks[i].Va, g_blocks[i].Size);
    g_blocks[i].Poisoned = TRUE;
  }
  kshim_big_unlock();
}

PHYSICAL_ADDRESS MmGetPhysicalAddress(PVOID BaseAddress)
{
  PHYSICAL_ADDRESS pa;
  BOOLEAN found = FALSE;
  kshim_big_lock();
  LONG i = FindContaining(BaseAddress);
  // 页块没有系统映射时这个虚拟地址已经不在地址空间里，内核返回 0：驱动据此判断 VidMm 是否还映射着这一页
  // （重新映射上之后又应收原物理地址）。池块没有这层含义，照旧。
  BOOLEAN gone = i >= 0 && g_blocks[i].Kind == BK_PAGES && g_blocks[i].Poisoned;
  pa.QuadPart = i >= 0 && !gone ? (LONGLONG)(g_blocks[i].Pa + ((PUCHAR)BaseAddress - g_blocks[i].Va)) : 0;
  kshim_big_unlock();
  if (i < 0) {
    ULONG64 mmio = kshim_mmio_pa_of(BaseAddress, &found);
    pa.QuadPart = found ? (LONGLONG)mmio : 0;
  }
  return pa;
}

// 源须落在 kshim 记录中仍存活的块内（按虚拟地址时页块还须有系统映射）。源已释放或不属于任何块时一个字节也不读，
// 返回 STATUS_ACCESS_VIOLATION：驱动不掌握源地址的生命周期时才改用 MmCopyMemory，kshim 不替它去读已释放的内存。
// 源跨出块尾时只拷到块尾，返回 STATUS_PARTIAL_COPY。按物理地址读没有映射的页照样可读（内核为此另建临时映射）。
NTSTATUS MmCopyMemory(PVOID TargetAddress, MM_COPY_ADDRESS SourceAddress, SIZE_T NumberOfBytes, ULONG Flags, PSIZE_T NumberOfBytesTransferred)
{
  kshim_require_irql("MmCopyMemory", APC_LEVEL);
  if (Flags != MM_COPY_MEMORY_PHYSICAL && Flags != MM_COPY_MEMORY_VIRTUAL) {
    kshim_fail("VERIFIER", "MmCopyMemory: flags 0x%lx must be MM_COPY_MEMORY_PHYSICAL or MM_COPY_MEMORY_VIRTUAL", Flags);
  }
  *NumberOfBytesTransferred = 0;
  kshim_big_lock();
  LONG i = -1;
  SIZE_T off = 0;
  if (Flags == MM_COPY_MEMORY_VIRTUAL) {
    i = FindContaining(SourceAddress.VirtualAddress);
    if (i >= 0 && g_blocks[i].Kind == BK_PAGES && g_blocks[i].Poisoned) i = -1;
    if (i >= 0) off = (SIZE_T)((PUCHAR)SourceAddress.VirtualAddress - g_blocks[i].Va);
  } else {
    ULONG64 pa = (ULONG64)SourceAddress.PhysicalAddress.QuadPart;
    for (ULONG k = 0; k < g_nblocks && i < 0; k++) {
      if (pa >= g_blocks[k].Pa && pa < g_blocks[k].Pa + g_blocks[k].Size) { i = (LONG)k; off = (SIZE_T)(pa - g_blocks[k].Pa); }
    }
  }
  if (i < 0) { kshim_big_unlock(); return STATUS_ACCESS_VIOLATION; }
  KSHIM_BLOCK *b = &g_blocks[i];
  SIZE_T n = min(NumberOfBytes, b->Size - off);
  if (b->Poisoned) KSHIM_UNPOISON(b->Va, b->Size);
  memcpy(TargetAddress, b->Va + off, n);
  if (b->Poisoned) KSHIM_POISON(b->Va, b->Size);
  kshim_big_unlock();
  *NumberOfBytesTransferred = n;
  return n == NumberOfBytes ? STATUS_SUCCESS : STATUS_PARTIAL_COPY;
}

// 一段覆盖到目前为止全部假物理地址的内存，表尾一项全 0；表是池块，调用方以 ExFreePool 释放（漏释放按泄漏报出）。
PPHYSICAL_MEMORY_RANGE MmGetPhysicalMemoryRanges(VOID)
{
  kshim_require_irql("MmGetPhysicalMemoryRanges", PASSIVE_LEVEL);
  PPHYSICAL_MEMORY_RANGE r = (PPHYSICAL_MEMORY_RANGE)PoolAlloc(2 * sizeof *r, TAG_PHYS, FALSE, TRUE, BK_POOL, "MmGetPhysicalMemoryRanges");
  if (!r) return NULL;
  kshim_big_lock();
  r[0].BaseAddress.QuadPart = (LONGLONG)KSHIM_PA_START;
  r[0].NumberOfBytes.QuadPart = (LONGLONG)(g_pa_next - KSHIM_PA_START);
  kshim_big_unlock();
  return r;
}

// x64 的 DMA 与 CPU 缓存一致，主机上的缓存维护不做事；保留调用点以免链接失败。
VOID KeFlushIoBuffers(PMDL Mdl, BOOLEAN ReadOperation, BOOLEAN DmaOperation)
{
  UNREFERENCED_PARAMETER(Mdl);
  UNREFERENCED_PARAMETER(ReadOperation);
  UNREFERENCED_PARAMETER(DmaOperation);
  kshim_big_lock();
  g_flush_calls++;
  kshim_big_unlock();
}

// KeFlushIoBuffers 的调用次数（本用例内计数）：CohFlushOnMap 只对归本驱动所有的页做缓存写回，判据看它增没增。
ULONG kshim_mem_flush_calls(VOID)
{
  ULONG n;
  kshim_big_lock();
  n = g_flush_calls;
  kshim_big_unlock();
  return n;
}

// 按 VA 的缓存维护（ARM64 上逐行 DC CIVAC）：作用在该 VA 此刻换算到的物理地址上。kshim 不模拟缓存，只记次数、最近
// 一次的 VA / 长度 / 物理地址；VA 落在已没有系统映射的页块里时，真机上是对无效地址做缓存维护（数据中止），按违例报出。
VOID KeInvalidateRangeAllCaches(PVOID BaseAddress, ULONG Length)
{
  kshim_big_lock();
  LONG i = FindContaining(BaseAddress);
  BOOLEAN gone = i >= 0 && g_blocks[i].Kind == BK_PAGES && g_blocks[i].Poisoned;
  g_dc_calls++;
  g_dc_va = BaseAddress;
  g_dc_bytes = Length;
  g_dc_pa = i >= 0 && !gone ? g_blocks[i].Pa + (ULONG64)((PUCHAR)BaseAddress - g_blocks[i].Va) : 0;
  kshim_big_unlock();
  if (gone) kshim_fail("VERIFIER", "KeInvalidateRangeAllCaches(%p, %lu): the address maps nothing (cache maintenance by VA on an unmapped page)", BaseAddress, Length);
}

ULONG kshim_mem_dc_clean_calls(VOID) { return g_dc_calls; }

ULONG64 kshim_mem_dc_clean_last(PVOID *Va, PULONG Bytes)
{
  if (Va) *Va = g_dc_va;
  if (Bytes) *Bytes = g_dc_bytes;
  return g_dc_pa;
}

ULONG kshim_mem_cache_mismatch(VOID) { return g_cache_mismatch; }

// ---- 内核运行库中的内存与字符串函数 ----
SIZE_T RtlCompareMemory(const VOID *Source1, const VOID *Source2, SIZE_T Length)
{
  SIZE_T i = 0;
  while (i < Length && ((const UCHAR *)Source1)[i] == ((const UCHAR *)Source2)[i]) i++;
  return i;
}

VOID RtlInitUnicodeString(PUNICODE_STRING DestinationString, PCWSTR SourceString)
{
  SIZE_T n = SourceString ? wcslen(SourceString) * sizeof(WCHAR) : 0;
  if (n > MAXUSHORT - sizeof(WCHAR)) kshim_fail("VERIFIER", "RtlInitUnicodeString: source of %Iu bytes exceeds UNICODE_STRING", n);
  DestinationString->Length = (USHORT)n;
  DestinationString->MaximumLength = (USHORT)(SourceString ? n + sizeof(WCHAR) : 0);
  DestinationString->Buffer = (PWCH)SourceString;
}

// 按内核语义：拷到目标容量为止（截断），不写结尾 NUL 以外的字节；源为 NULL 时目标长度置 0。
VOID RtlCopyUnicodeString(PUNICODE_STRING DestinationString, PCUNICODE_STRING SourceString)
{
  if (!SourceString) { DestinationString->Length = 0; return; }
  USHORT n = SourceString->Length <= DestinationString->MaximumLength ? SourceString->Length : DestinationString->MaximumLength;
  memmove(DestinationString->Buffer, SourceString->Buffer, n);
  DestinationString->Length = n;
  if (n + sizeof(WCHAR) <= DestinationString->MaximumLength) DestinationString->Buffer[n / sizeof(WCHAR)] = L'\0';
}

// 容量不够时不改目标，回 STATUS_BUFFER_TOO_SMALL。
NTSTATUS RtlAppendUnicodeStringToString(PUNICODE_STRING Destination, PCUNICODE_STRING Source)
{
  USHORT n = Source->Length;
  if (n == 0) return STATUS_SUCCESS;
  if ((ULONG)Destination->Length + n > Destination->MaximumLength) return STATUS_BUFFER_TOO_SMALL;
  memmove((PUCHAR)Destination->Buffer + Destination->Length, Source->Buffer, n);
  Destination->Length = (USHORT)(Destination->Length + n);
  if ((ULONG)Destination->Length + sizeof(WCHAR) <= Destination->MaximumLength) Destination->Buffer[Destination->Length / sizeof(WCHAR)] = L'\0';
  return STATUS_SUCCESS;
}

// 不区分大小写时按 RtlUpcaseUnicodeChar 的口径只折叠 ASCII 字母（驱动比较的是注册表值名与设备名，都是 ASCII）。
BOOLEAN RtlEqualUnicodeString(PCUNICODE_STRING String1, PCUNICODE_STRING String2, BOOLEAN CaseInSensitive)
{
  if (String1->Length != String2->Length) return FALSE;
  for (USHORT i = 0; i < String1->Length / sizeof(WCHAR); i++) {
    WCHAR a = String1->Buffer[i], b = String2->Buffer[i];
    if (CaseInSensitive) {
      if (a >= L'a' && a <= L'z') a = (WCHAR)(a - L'a' + L'A');
      if (b >= L'a' && b <= L'z') b = (WCHAR)(b - L'a' + L'A');
    }
    if (a != b) return FALSE;
  }
  return TRUE;
}

// 系统地址范围的起点。驱动用 MM_SYSTEM_RANGE_START 区分"内核地址"与"用户地址或小整数"（只解引用前者）；kshim 的池块、
// 页块与映射都是宿主用户态地址，取 Windows 用户态最低的可分配地址 64 KiB，使它们都算内核地址，而 NULL 与小整数照旧不算。
PVOID const MmSystemRangeStart = (PVOID)(ULONG_PTR)0x10000;

// 用户态地址的探测上限。驱动的 0xE12 BO_CPU_SYNC（escape.c 的 RkgEscBoCpuSync）拿它核调用者给的地址段不越过用户态；
// 取 x64 上的真实值 0x7FFFFFFF0000（ntddk.h 的 AMD64 一支声明为 const ULONG64），kshim 的宿主地址都落在它之下。
ULONG64 const MmUserProbeAddress = 0x7FFFFFFF0000ull;

// ---- 分页池毒化 ----
VOID kshim_mem_set_paged_poison(BOOLEAN Poison)
{
  if (!g_guard || Poison == g_poisoned) return;
  kshim_big_lock();
  for (ULONG i = 0; i < g_nblocks; i++) {
    if (g_blocks[i].Paged) {
      if (Poison) KSHIM_POISON(g_blocks[i].Va, g_blocks[i].Size);
      else KSHIM_UNPOISON(g_blocks[i].Va, g_blocks[i].Size);
    }
  }
  g_poisoned = Poison;
  kshim_big_unlock();
}

VOID kshim_paged_guard(BOOLEAN Enable)
{
  if (!Enable) kshim_mem_set_paged_poison(FALSE);
  g_guard = Enable;
}

// ---- 用例 ----
VOID kshim_mem_reset(VOID)
{
  kshim_big_lock();
  g_fail_at = g_alloc_calls = g_injected = 0;
  g_mdl_allocs = 0;
  g_dc_calls = 0;
  g_dc_va = NULL;
  g_dc_bytes = 0;
  g_dc_pa = 0;
  g_cache_mismatch = 0;
  g_guard = TRUE;
  if (!g_nblocks) {
    g_seq = 0;
    g_pa_next = KSHIM_PA_START;
  }
  kshim_big_unlock();
}

VOID kshim_mem_case_end(VOID)
{
  char tag[5];
  kshim_big_lock();
  if (!g_nblocks) { kshim_big_unlock(); return; }
  SIZE_T bytes = 0;
  for (ULONG i = 0; i < g_nblocks; i++) {
    const KSHIM_BLOCK *b = &g_blocks[i];
    bytes += b->Size;
    if (i < 16) {
      printf("KSHIM-LEAK: not freed: #%lu %s tag '%s' %Iu bytes at %p (%s, allocated at IRQL %u)\n", b->Seq, b->Api, TagStr(b->Tag, tag), b->Size,
        b->Va, b->Kind == BK_PAGES ? "pages" : b->Kind == BK_MDL ? "MDL" : b->Paged ? "paged pool" : "nonpaged pool", b->Irql);
    }
  }
  kshim_fail("LEAK", "case end: %lu block(s), %Iu bytes not freed", g_nblocks, bytes);
}
