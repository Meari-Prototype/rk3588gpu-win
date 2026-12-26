// test_kshim_self.c：kshim 自身的单测。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：TST-HOST-KMD
//
// 不带参数运行正向用例：每项检查一行 "  ok   <说明>" 或 "  FAIL <说明>: <条件>"，末行 "RESULT: PASS" 或 "RESULT: FAIL"。
// 死亡用例由 test\run-kshim.ps1 逐个在子进程中运行，每个用例运行两次：
//   test_kshim_self.exe --death <名字> clean    去掉缺陷：须以 0 退出，输出 "DEATH <名字> clean: survived"
//   test_kshim_self.exe --death <名字> defect   带上缺陷：须以表中的退出码退出，输出含表中的文字
// --list-death 按 "名字<TAB>退出码<TAB>文字" 逐行列出死亡用例表，run-kshim.ps1 据此运行，表只在本文件维护。
//
// 输入除设想值外取真实定义：生产代码的总头 rk3588gpu.h（经 kshim 编译即核对了 ntddk.h、dispmprt.h、ntstrsafe.h 与驱动头
// 的整条包含链），其中的 GPU_MMIO_PHYS、GPU_POOL_MAX_PA、GPU_POOL_TAG 与 regs.h 的 AS_TRANSTAB / AS_COMMAND / AS_STATUS；
// WDK 原件的宏与内联函数（KeAcquireSpinLock、KeRaiseIrql、ExInitializeFastMutex、ExAllocatePoolZero、
// MmGetSystemAddressForMdlSafe、MmGetMdlPfnArray、KeQueryInterruptTime、KeQuerySystemTime、KeQueryTickCount、
// ExGetCurrentResourceThread）与常量（POOL_FLAG_*、NonPagedPoolNx、SynchronizationEvent、SynchronizationTimer、
// DelayedWorkQueue、MdlMappingNoExecute）。
#include "kshim.h"
#include "rk3588gpu.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define TAG_TEST 'tsTk'   // 内存中依次为 "kTst"

static ULONG g_ok, g_bad;
static volatile UCHAR g_sink;   // 读出的值写到这里，编译器不能删去读

static VOID Check(BOOLEAN Cond, const char *Expr, const char *Fmt, ...)
{
  char what[256];
  va_list ap;
  va_start(ap, Fmt);
  vsnprintf(what, sizeof what, Fmt, ap);
  va_end(ap);
  if (Cond) { g_ok++; printf("  ok   %s\n", what); }
  else { g_bad++; printf("  FAIL %s: %s\n", what, Expr); }
}
#define CHECK(c, ...) Check((BOOLEAN)!!(c), #c, __VA_ARGS__)

static BOOLEAN AllBytes(const VOID *P, SIZE_T N, UCHAR V)
{
  for (SIZE_T i = 0; i < N; i++) if (((const UCHAR *)P)[i] != V) return FALSE;
  return TRUE;
}

// ---- 内存 ----
static VOID TestPool(VOID)
{
  kshim_case_begin("pool");
  PUCHAR a = (PUCHAR)ExAllocatePool2(POOL_FLAG_NON_PAGED, 64, GPU_POOL_TAG);
  PUCHAR b = (PUCHAR)ExAllocatePool2(POOL_FLAG_PAGED | POOL_FLAG_UNINITIALIZED, 32, TAG_TEST);
  PUCHAR c = (PUCHAR)ExAllocatePoolWithTag(NonPagedPoolNx, 16, TAG_TEST);
  PUCHAR z = (PUCHAR)ExAllocatePoolZero(NonPagedPoolNx, 24, TAG_TEST);
  CHECK(a && AllBytes(a, 64, 0), "pool: ExAllocatePool2(POOL_FLAG_NON_PAGED, tag GPU_POOL_TAG) returns 64 zeroed bytes");
  CHECK(b && AllBytes(b, 32, 0xC5), "pool: POOL_FLAG_UNINITIALIZED leaves the 0xC5 fill");
  CHECK(c && AllBytes(c, 16, 0xC5), "pool: ExAllocatePoolWithTag(NonPagedPoolNx) is not zeroed (0xC5 fill)");
  CHECK(z && AllBytes(z, 24, 0), "pool: ExAllocatePoolZero (wdm.h inline, POOL_ZERO_ALLOCATION) returns zeroed bytes");
  CHECK(kshim_mem_outstanding() == 4, "pool: 4 blocks outstanding before free (got %lu)", kshim_mem_outstanding());
  ExFreePoolWithTag(a, GPU_POOL_TAG);
  ExFreePool(b);
  ExFreePool(c);
  ExFreePool(z);
  CHECK(kshim_mem_outstanding() == 0, "pool: ExFreePoolWithTag / ExFreePool release every block");
  kshim_fail_alloc_at(2);
  PVOID p1 = ExAllocatePool2(POOL_FLAG_NON_PAGED, 8, TAG_TEST);
  PVOID p2 = ExAllocatePool2(POOL_FLAG_NON_PAGED, 8, TAG_TEST);
  PVOID p3 = ExAllocatePool2(POOL_FLAG_NON_PAGED, 8, TAG_TEST);
  CHECK(p1 && !p2 && p3 && kshim_alloc_failures() == 1, "pool: kshim_fail_alloc_at(2) fails exactly the 2nd allocation");
  ExFreePool(p1);
  ExFreePool(p3);
  kshim_case_end();
}

static VOID TestMdl(VOID)
{
  kshim_case_begin("mdl");
  PHYSICAL_ADDRESS lo, hi, skip;
  lo.QuadPart = 0;
  hi.QuadPart = GPU_POOL_MAX_PA;   // 驱动的 GPU 内存池要求物理地址在 4 GiB 以下
  skip.QuadPart = 0;
  PMDL m = MmAllocatePagesForMdlEx(lo, hi, skip, 3 * PAGE_SIZE + 100, MmCached, 0);
  CHECK(m && MmGetMdlByteCount(m) == 4 * PAGE_SIZE, "mdl: MmAllocatePagesForMdlEx(3 pages + 100 bytes) describes 4 pages");
  PPFN_NUMBER pfn = MmGetMdlPfnArray(m);
  CHECK(pfn[1] == pfn[0] + 1 && pfn[3] == pfn[0] + 3 && ((ULONG64)pfn[3] << PAGE_SHIFT) + PAGE_SIZE - 1 <= GPU_POOL_MAX_PA,
    "mdl: PFNs are contiguous and inside the requested range (<= GPU_POOL_MAX_PA)");
  PUCHAR va = (PUCHAR)MmGetSystemAddressForMdlSafe(m, NormalPagePriority | MdlMappingNoExecute);
  CHECK(va && BYTE_OFFSET(va) == 0 && AllBytes(va, 4 * PAGE_SIZE, 0), "mdl: MmGetSystemAddressForMdlSafe maps 4 zeroed pages at a page boundary");
  CHECK(MmGetPhysicalAddress(va + PAGE_SIZE + 0x123).QuadPart == ((LONGLONG)pfn[1] << PAGE_SHIFT) + 0x123,
    "mdl: MmGetPhysicalAddress of the mapping agrees with the PFN array");
  CHECK(MmGetSystemAddressForMdlSafe(m, NormalPagePriority) == va && (m->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA),
    "mdl: a mapped MDL returns MappedSystemVa again (MDL_MAPPED_TO_SYSTEM_VA)");
  va[5] = 7;
  MmUnmapLockedPages(va, m);
  PUCHAR va2 = (PUCHAR)MmMapLockedPagesSpecifyCache(m, KernelMode, MmCached, NULL, FALSE, NormalPagePriority);
  CHECK(va2 && va2[5] == 7, "mdl: pages keep their contents across unmap and remap");
  MmUnmapLockedPages(va2, m);
  MmFreePagesFromMdl(m);
  ExFreePool(m);

  PUCHAR buf = (PUCHAR)ExAllocatePool2(POOL_FLAG_NON_PAGED, 6000, TAG_TEST);
  PMDL m2 = IoAllocateMdl(buf + 100, 5000, FALSE, FALSE, NULL);
  CHECK(m2 && MmGetMdlByteOffset(m2) == BYTE_OFFSET(buf + 100) && MmGetMdlByteCount(m2) == 5000, "mdl: IoAllocateMdl fills ByteOffset and ByteCount");
  MmBuildMdlForNonPagedPool(m2);
  CHECK(MmGetSystemAddressForMdlSafe(m2, NormalPagePriority) == buf + 100, "mdl: a nonpaged-pool MDL maps to the pool address (MDL_SOURCE_IS_NONPAGED_POOL)");
  CHECK(((LONGLONG)MmGetMdlPfnArray(m2)[0] << PAGE_SHIFT) + MmGetMdlByteOffset(m2) == MmGetPhysicalAddress(buf + 100).QuadPart,
    "mdl: MmBuildMdlForNonPagedPool PFNs agree with MmGetPhysicalAddress");
  IoFreeMdl(m2);
  ExFreePool(buf);

  kshim_fail_alloc_at(1);
  CHECK(MmAllocatePagesForMdlEx(lo, hi, skip, PAGE_SIZE, MmCached, 0) == NULL, "mdl: kshim_fail_alloc_at(1) fails MmAllocatePagesForMdlEx");
  hi.QuadPart = 0xFFFFF;   // 1 MiB 以下没有可分配的假物理页
  CHECK(MmAllocatePagesForMdlEx(lo, hi, skip, PAGE_SIZE, MmCached, 0) == NULL, "mdl: a physical range kshim cannot satisfy returns NULL");
  kshim_case_end();
}

// MmCopyMemory、MmGetPhysicalMemoryRanges、MmProbeAndLockPages 与两个运行库函数：驱动按地址读可能已失效的内存时的几种情形。
static VOID TestCopyAndProbe(VOID)
{
  kshim_case_begin("copy-probe");
  UCHAR dst[64];
  SIZE_T got = 0;
  MM_COPY_ADDRESS src;
  PUCHAR buf = (PUCHAR)ExAllocatePool2(POOL_FLAG_NON_PAGED, 64, TAG_TEST);
  for (UCHAR i = 0; i < 64; i++) buf[i] = i;
  src.VirtualAddress = buf + 8;
  NTSTATUS st = MmCopyMemory(dst, src, 16, MM_COPY_MEMORY_VIRTUAL, &got);
  CHECK(st == STATUS_SUCCESS && got == 16 && dst[0] == 8 && dst[15] == 23, "copy: MmCopyMemory(MM_COPY_MEMORY_VIRTUAL) inside a live block copies every byte");
  src.VirtualAddress = buf + 56;
  st = MmCopyMemory(dst, src, 16, MM_COPY_MEMORY_VIRTUAL, &got);
  CHECK(st == STATUS_PARTIAL_COPY && got == 8, "copy: a source crossing the block end stops there (STATUS_PARTIAL_COPY, 8 bytes)");
  ExFreePool(buf);
  src.VirtualAddress = buf + 8;
  st = MmCopyMemory(dst, src, 16, MM_COPY_MEMORY_VIRTUAL, &got);
  CHECK(st == STATUS_ACCESS_VIOLATION && got == 0, "copy: a freed source is not read (STATUS_ACCESS_VIOLATION, 0 bytes, no ASan report)");

  PHYSICAL_ADDRESS lo, hi, skip;
  lo.QuadPart = 0;
  hi.QuadPart = GPU_POOL_MAX_PA;
  skip.QuadPart = 0;
  PMDL m = MmAllocatePagesForMdlEx(lo, hi, skip, PAGE_SIZE, MmCached, 0);
  PUCHAR va = (PUCHAR)MmGetSystemAddressForMdlSafe(m, NormalPagePriority);
  va[100] = 0x5A;
  PHYSICAL_ADDRESS pa = MmGetPhysicalAddress(va + 100);
  MmUnmapLockedPages(va, m);
  CHECK(MmGetPhysicalAddress(va + 100).QuadPart == 0, "mdl: an unmapped page block has no physical address (MmGetPhysicalAddress is 0)");
  src.PhysicalAddress = pa;
  st = MmCopyMemory(dst, src, 1, MM_COPY_MEMORY_PHYSICAL, &got);
  CHECK(st == STATUS_SUCCESS && got == 1 && dst[0] == 0x5A, "copy: MM_COPY_MEMORY_PHYSICAL reads a page that has no mapping");
  PPHYSICAL_MEMORY_RANGE ram = MmGetPhysicalMemoryRanges();
  CHECK(ram && ram[0].BaseAddress.QuadPart <= pa.QuadPart && pa.QuadPart < ram[0].BaseAddress.QuadPart + ram[0].NumberOfBytes.QuadPart &&
    ram[1].BaseAddress.QuadPart == 0 && ram[1].NumberOfBytes.QuadPart == 0, "copy: MmGetPhysicalMemoryRanges covers the page and ends with a zero entry");
  ExFreePool(ram);

  // paging.c 的写法：IoAllocateMdl + MmProbeAndLockPages(KernelMode, IoReadAccess)，异常由 __try/__except 接住。
  PMDL pm = IoAllocateMdl(va, PAGE_SIZE, FALSE, FALSE, NULL);
  NTSTATUS code = STATUS_SUCCESS;
  __try { MmProbeAndLockPages(pm, KernelMode, IoReadAccess); } __except (EXCEPTION_EXECUTE_HANDLER) { code = GetExceptionCode(); }
  CHECK(code == STATUS_ACCESS_VIOLATION && !(pm->MdlFlags & MDL_PAGES_LOCKED), "probe: MmProbeAndLockPages on an unmapped page raises STATUS_ACCESS_VIOLATION");
  va = (PUCHAR)MmMapLockedPagesSpecifyCache(m, KernelMode, MmCached, NULL, FALSE, NormalPagePriority);
  CHECK(MmGetPhysicalAddress(va + 100).QuadPart == pa.QuadPart, "mdl: the physical address is back once the page is mapped again");
  code = STATUS_SUCCESS;
  __try { MmProbeAndLockPages(pm, KernelMode, IoReadAccess); } __except (EXCEPTION_EXECUTE_HANDLER) { code = GetExceptionCode(); }
  CHECK(code == STATUS_SUCCESS && (pm->MdlFlags & MDL_PAGES_LOCKED) && MmGetMdlPfnArray(pm)[0] == MmGetMdlPfnArray(m)[0],
    "probe: MmProbeAndLockPages on the mapped page locks it with the page's PFN");
  MmUnlockPages(pm);
  IoFreeMdl(pm);
  MmUnmapLockedPages(va, m);
  MmFreePagesFromMdl(m);
  ExFreePool(m);

  UNICODE_STRING us;
  RtlInitUnicodeString(&us, L"MpoEnable");
  CHECK(us.Length == 18 && us.MaximumLength == 20 && us.Buffer[0] == L'M', "rtl: RtlInitUnicodeString counts bytes without and with the terminator");
  CHECK(RtlCompareMemory("abcdef", "abcXef", 6) == 3, "rtl: RtlCompareMemory returns the length of the equal prefix");
  kshim_case_end();
}

// 页表页的锁：驱动锁住 VidMm 的页之后，VidMm 归还这份页不得真正释放宿主内存，最后一个解锁才释放。
static VOID TestPagesLocked(VOID)
{
  kshim_case_begin("pages-locked");
  PHYSICAL_ADDRESS lo, hi, skip;
  lo.QuadPart = 0;
  hi.QuadPart = GPU_POOL_MAX_PA;
  skip.QuadPart = 0;
  PMDL v = MmAllocatePagesForMdlEx(lo, hi, skip, 2 * PAGE_SIZE, MmCached, 0);
  PUCHAR va = (PUCHAR)MmGetSystemAddressForMdlSafe(v, NormalPagePriority);
  va[0] = 0x3C;                                                             // VidMm 侧写下的内容
  PMDL pm = IoAllocateMdl(va, PAGE_SIZE, FALSE, FALSE, NULL);
  MmProbeAndLockPages(pm, KernelMode, IoReadAccess);                        // 驱动：生成记录时锁住这一页
  MmUnmapLockedPages(va, v);
  MmFreePagesFromMdl(v);                                                    // VidMm：页还锁着，只记待释放
  ExFreePool(v);
  CHECK(kshim_mem_outstanding() == 2, "lock: VidMm's free of locked pages keeps them tracked (got %lu blocks)", kshim_mem_outstanding());
  PUCHAR map = (PUCHAR)MmMapLockedPagesSpecifyCache(pm, KernelMode, MmCached, NULL, FALSE, NormalPagePriority);
  CHECK(map && map[0] == 0x3C, "lock: the locked page still holds its contents after VidMm's free");
  map[1] = 0x77;                                                            // 经自己的映射写
  MmUnmapLockedPages(map, pm);
  map = (PUCHAR)MmMapLockedPagesSpecifyCache(pm, KernelMode, MmCached, NULL, FALSE, NormalPagePriority);
  CHECK(map && map[0] == 0x3C && map[1] == 0x77, "lock: a write through the driver's mapping lands in the locked page");
  MmUnmapLockedPages(map, pm);
  MmUnlockPages(pm);                                                        // 最后一个锁引用 → 真正释放
  IoFreeMdl(pm);
  CHECK(kshim_mem_outstanding() == 0, "lock: the last MmUnlockPages runs the deferred free (got %lu blocks)", kshim_mem_outstanding());
  kshim_case_end();
}

// 同一页被两个 MDL 各锁一次（两条排队记录锁同一张表页）：先解锁、释放的那个 MDL 不算漏解锁；页留到第二个解锁才释放。
static VOID TestPagesLockedTwice(VOID)
{
  kshim_case_begin("pages-locked-twice");
  PHYSICAL_ADDRESS lo, hi, skip;
  lo.QuadPart = 0;
  hi.QuadPart = GPU_POOL_MAX_PA;
  skip.QuadPart = 0;
  PMDL v = MmAllocatePagesForMdlEx(lo, hi, skip, PAGE_SIZE, MmWriteCombined, 0);
  PUCHAR va = (PUCHAR)MmMapLockedPagesSpecifyCache(v, KernelMode, MmWriteCombined, NULL, FALSE, NormalPagePriority);
  PMDL a = IoAllocateMdl(va, PAGE_SIZE, FALSE, FALSE, NULL);
  PMDL b = IoAllocateMdl(va, PAGE_SIZE, FALSE, FALSE, NULL);
  MmProbeAndLockPages(a, KernelMode, IoModifyAccess);
  MmProbeAndLockPages(b, KernelMode, IoModifyAccess);
  MmUnmapLockedPages(va, v);
  MmFreePagesFromMdl(v);                                                    // VidMm：页还被两个 MDL 锁着，只记待释放
  ExFreePool(v);
  MmUnlockPages(a);                                                         // 第一个解锁、释放：b 还锁着，不报"漏解锁"
  IoFreeMdl(a);
  CHECK(kshim_mem_outstanding() == 2, "lock twice: the page stays while the second MDL still holds it (got %lu blocks: page + MDL b)",
    kshim_mem_outstanding());
  PUCHAR map = (PUCHAR)MmMapLockedPagesSpecifyCache(b, KernelMode, MmWriteCombined, NULL, FALSE, NormalPagePriority);
  CHECK(map != NULL, "lock twice: the page held by the second MDL can still be mapped");
  MmUnmapLockedPages(map, b);
  MmUnlockPages(b);
  IoFreeMdl(b);
  CHECK(kshim_mem_outstanding() == 0, "lock twice: the second MmUnlockPages runs the deferred free (got %lu blocks)", kshim_mem_outstanding());
  kshim_case_end();
}

// 缓存维护与映射属性的观测：KeInvalidateRangeAllCaches 记下 VA 换算到的物理地址；映射页块时请求的类型与分配时的
// 类型不同就计一次（最坏情形下的属性别名）。驱动的用例据此核对"写后清理落在刚写的那页上""第二份映射与原映射同类型"。
static VOID TestCacheObserve(VOID)
{
  kshim_case_begin("cache-observe");
  PHYSICAL_ADDRESS lo, hi, skip;
  lo.QuadPart = 0;
  hi.QuadPart = GPU_POOL_MAX_PA;
  skip.QuadPart = 0;
  PMDL v = MmAllocatePagesForMdlEx(lo, hi, skip, PAGE_SIZE, MmWriteCombined, 0);
  PUCHAR va = (PUCHAR)MmMapLockedPagesSpecifyCache(v, KernelMode, MmWriteCombined, NULL, FALSE, NormalPagePriority);
  ULONG64 pa = (ULONG64)MmGetMdlPfnArray(v)[0] << PAGE_SHIFT;
  CHECK(kshim_mem_cache_mismatch() == 0, "cache: mapping a WC page block as WC is not a mismatch");
  KeInvalidateRangeAllCaches(va + 0x40, 24);
  PVOID cva = NULL;
  ULONG cbytes = 0;
  ULONG64 cpa = kshim_mem_dc_clean_last(&cva, &cbytes);
  CHECK(kshim_mem_dc_clean_calls() == 1 && cva == va + 0x40 && cbytes == 24 && cpa == pa + 0x40,
    "cache: KeInvalidateRangeAllCaches records the VA, the length and the physical address it maps to (pa 0x%llx, want 0x%llx)", cpa, pa + 0x40);
  PMDL pm = IoAllocateMdl(va, PAGE_SIZE, FALSE, FALSE, NULL);
  MmProbeAndLockPages(pm, KernelMode, IoModifyAccess);
  MmUnmapLockedPages(va, v);
  PUCHAR map = (PUCHAR)MmMapLockedPagesSpecifyCache(pm, KernelMode, MmNonCached, NULL, FALSE, NormalPagePriority);
  CHECK(map != NULL && kshim_mem_cache_mismatch() == 1, "cache: a second mapping of a WC page requested MmNonCached counts as a mismatch (%lu)",
    kshim_mem_cache_mismatch());
  MmUnmapLockedPages(map, pm);
  map = (PUCHAR)MmMapLockedPagesSpecifyCache(pm, KernelMode, MmWriteCombined, NULL, FALSE, NormalPagePriority);
  CHECK(map != NULL && kshim_mem_cache_mismatch() == 1, "cache: requesting the page's own type (WC) adds no mismatch (%lu)", kshim_mem_cache_mismatch());
  MmUnmapLockedPages(map, pm);
  MmUnlockPages(pm);
  IoFreeMdl(pm);
  MmFreePagesFromMdl(v);
  ExFreePool(v);
  kshim_case_end();
}

// ---- 同步 ----
static VOID AtIrql(PVOID P) { *(KIRQL *)P = KeGetCurrentIrql(); }

static VOID TestIrqlAndSpin(VOID)
{
  kshim_case_begin("spin");
  KSPIN_LOCK a, b;
  KIRQL o1, o2, seen;
  KeInitializeSpinLock(&a);
  KeInitializeSpinLock(&b);
  kshim_lock_name(&a, "A");
  kshim_lock_name(&b, "B");
  KeAcquireSpinLock(&a, &o1);
  CHECK(KeGetCurrentIrql() == DISPATCH_LEVEL && o1 == PASSIVE_LEVEL, "sync: KeAcquireSpinLock raises PASSIVE_LEVEL to DISPATCH_LEVEL");
  KeAcquireSpinLockAtDpcLevel(&b);
  KeReleaseSpinLockFromDpcLevel(&b);
  KeReleaseSpinLock(&a, o1);
  CHECK(KeGetCurrentIrql() == PASSIVE_LEVEL, "sync: KeReleaseSpinLock restores PASSIVE_LEVEL");
  CHECK(kshim_lock_order_known(&a, &b) && !kshim_lock_order_known(&b, &a), "sync: nesting A then B records the order A -> B only");
  KeAcquireSpinLock(&a, &o1);
  KeAcquireSpinLock(&b, &o2);
  KeReleaseSpinLock(&b, o2);
  KeReleaseSpinLock(&a, o1);
  CHECK(o2 == DISPATCH_LEVEL, "sync: the same order again passes; nested KeAcquireSpinLock returns DISPATCH_LEVEL");
  KeRaiseIrql(KSHIM_DIRQL, &o1);
  CHECK(KeGetCurrentIrql() == KSHIM_DIRQL && o1 == PASSIVE_LEVEL, "sync: KeRaiseIrql to a device IRQL");
  KeLowerIrql(o1);
  kshim_run_at_irql(DISPATCH_LEVEL, AtIrql, &seen);
  CHECK(seen == DISPATCH_LEVEL && KeGetCurrentIrql() == PASSIVE_LEVEL, "sync: kshim_run_at_irql runs at the given IRQL and restores it");
  PUCHAR pg = (PUCHAR)ExAllocatePool2(POOL_FLAG_PAGED, 16, TAG_TEST);
  PUCHAR np = (PUCHAR)ExAllocatePool2(POOL_FLAG_NON_PAGED, 16, TAG_TEST);
  KeAcquireSpinLock(&a, &o1);
  np[0] = 1;
  KeReleaseSpinLock(&a, o1);
  pg[0] = 2;
  CHECK(np[0] == 1 && pg[0] == 2, "sync: nonpaged pool is usable at DISPATCH_LEVEL, paged pool again after IRQL drops");
  ExFreePool(pg);
  ExFreePool(np);
  kshim_case_end();
}

static VOID TestMutexes(VOID)
{
  kshim_case_begin("mutex");
  FAST_MUTEX fm;
  ExInitializeFastMutex(&fm);
  ExAcquireFastMutex(&fm);
  CHECK(KeGetCurrentIrql() == APC_LEVEL, "sync: ExAcquireFastMutex raises to APC_LEVEL");
  ExReleaseFastMutex(&fm);
  CHECK(KeGetCurrentIrql() == PASSIVE_LEVEL, "sync: ExReleaseFastMutex restores PASSIVE_LEVEL");
  KGUARDED_MUTEX gm;
  KeInitializeGuardedMutex(&gm);
  KeAcquireGuardedMutex(&gm);
  KeReleaseGuardedMutex(&gm);
  KMUTEX km;
  KeInitializeMutex(&km, 0);
  NTSTATUS s1 = KeWaitForSingleObject(&km, Executive, KernelMode, FALSE, NULL);
  NTSTATUS s2 = KeWaitForSingleObject(&km, Executive, KernelMode, FALSE, NULL);
  CHECK(s1 == STATUS_SUCCESS && s2 == STATUS_SUCCESS && km.Header.SignalState == -1 && km.OwnerThread == KeGetCurrentThread(),
    "sync: KMUTEX is recursive for its owner (SignalState -1, OwnerThread = KeGetCurrentThread())");
  KeReleaseMutex(&km, FALSE);
  KeReleaseMutex(&km, FALSE);
  CHECK(km.Header.SignalState == 1 && km.OwnerThread == NULL, "sync: releasing both levels frees the KMUTEX");

  ERESOURCE r;
  ExInitializeResourceLite(&r);
  KeEnterCriticalRegion();
  ExAcquireResourceExclusiveLite(&r, TRUE);
  ExAcquireResourceSharedLite(&r, TRUE);
  CHECK(ExIsResourceAcquiredExclusiveLite(&r) && ExIsResourceAcquiredSharedLite(&r) == 2, "sync: the exclusive owner may also acquire shared (2 levels)");
  ExReleaseResourceLite(&r);
  ExReleaseResourceLite(&r);
  ExAcquireResourceSharedLite(&r, TRUE);
  CHECK(!ExIsResourceAcquiredExclusiveLite(&r) && ExIsResourceAcquiredSharedLite(&r) == 1, "sync: shared acquisition is not exclusive");
  ExReleaseResourceLite(&r);
  KeLeaveCriticalRegion();
  ExDeleteResourceLite(&r);

  KEVENT ev;
  LARGE_INTEGER zero;
  zero.QuadPart = 0;
  KeInitializeEvent(&ev, SynchronizationEvent, FALSE);
  CHECK(KeReadStateEvent(&ev) == 0 && KeSetEvent(&ev, 0, FALSE) == 0 && KeReadStateEvent(&ev) == 1, "sync: KeSetEvent signals and returns the previous state");
  CHECK(KeWaitForSingleObject(&ev, Executive, KernelMode, FALSE, &zero) == STATUS_SUCCESS && KeReadStateEvent(&ev) == 0,
    "sync: a SynchronizationEvent resets when it satisfies a wait");
  CHECK(KeWaitForSingleObject(&ev, Executive, KernelMode, FALSE, &zero) == STATUS_TIMEOUT, "sync: a zero-timeout wait on an unsignaled event times out");

  EX_RUNDOWN_REF rr;
  ExInitializeRundownProtection(&rr);
  BOOLEAN g1 = ExAcquireRundownProtection(&rr), g2 = ExAcquireRundownProtection(&rr);
  ExReleaseRundownProtection(&rr);
  ExReleaseRundownProtection(&rr);
  ExWaitForRundownProtectionRelease(&rr);
  CHECK(g1 && g2 && !ExAcquireRundownProtection(&rr), "sync: after ExWaitForRundownProtectionRelease no new reference is granted");
  kshim_case_end();
}

// 生产代码的持锁断言（rk3588gpu.h 的 RkgLockAssertHeld、render.h 的 RkgHwGateAssert*）在持锁时放行：没放行会以 70 退出，
// 走到末尾那条 CHECK 本身就证明前面 5 次断言都放行了。违例的两种情形在死亡用例 lock-not-held、lock-held-shared。
static VOID TestLockAssertHeld(VOID)
{
  kshim_case_begin("lock-assert");
  RKG_LOCK l;
  RkgLockInit(&l);
  kshim_lock_name(&l, "SchedLock");
  RkgLockAcquire(&l);
  RkgLockAssertHeld(&l);
  RkgLockAcquire(&l);                                 // 递归持有同样放行
  RkgLockAssertHeld(&l);
  RkgLockRelease(&l);
  RkgLockRelease(&l);

  ERESOURCE r;
  ExInitializeResourceLite(&r);
  kshim_lock_name(&r, "HwGate");
  KeEnterCriticalRegion();
  (VOID)ExAcquireResourceSharedLite(&r, TRUE);
  kshim_lock_assert_held(&r, FALSE, __FUNCTION__, "&r");   // RkgHwGateAssertHeld 的一支：只共享持有也算持有
  ExReleaseResourceLite(&r);
  (VOID)ExAcquireResourceExclusiveLite(&r, TRUE);
  kshim_lock_assert_held(&r, FALSE, __FUNCTION__, "&r");
  kshim_lock_assert_held(&r, TRUE, __FUNCTION__, "&r");    // RkgHwGateAssertExclusive 的一支
  ExReleaseResourceLite(&r);
  KeLeaveCriticalRegion();
  ExDeleteResourceLite(&r);
  CHECK(!kshim_lock_held_by_current(&l) && !kshim_lock_held_by_current(&r),
    "sync: kshim_lock_assert_held passes for a KMUTEX held once and twice and for an ERESOURCE held shared (shared allowed) "
    "and exclusive (both modes)");
  kshim_case_end();
}

typedef struct {
  PERESOURCE Res;
  ERESOURCE_THREAD Owner;
  BOOLEAN ForThread;
} XREL;

static VOID CrossRelease(PVOID P)
{
  XREL *x = (XREL *)P;
  if (x->ForThread) ExReleaseResourceForThreadLite(x->Res, x->Owner);
  else ExReleaseResourceLite(x->Res);
}

// 一条线程独占获取，另一条线程代为释放：ExReleaseResourceForThreadLite 的用法；ForThread 为 FALSE 是缺陷写法。
static VOID CrossThreadRelease(BOOLEAN ForThread)
{
  ERESOURCE r;
  ExInitializeResourceLite(&r);
  KeEnterCriticalRegion();
  ExAcquireResourceExclusiveLite(&r, TRUE);
  XREL x = { &r, ExGetCurrentResourceThread(), ForThread };
  kshim_thread_join(kshim_thread_start(CrossRelease, &x));
  CHECK(!ExIsResourceAcquiredExclusiveLite(&r), "sync: ExReleaseResourceForThreadLite on a second thread releases the owner's ERESOURCE");
  KeLeaveCriticalRegion();
  ExDeleteResourceLite(&r);
}

typedef struct {
  KSPIN_LOCK Lock;
  LONG Plain;      // 只在锁内加，不用原子操作：最终值正确即证明互斥
  KEVENT Go;
  NTSTATUS Waited;
} CONTEND;

static VOID Bump(PVOID P)
{
  CONTEND *c = (CONTEND *)P;
  for (int i = 0; i < 5000; i++) {
    KIRQL o;
    KeAcquireSpinLock(&c->Lock, &o);
    c->Plain++;
    KeReleaseSpinLock(&c->Lock, o);
  }
}

static VOID WaitGo(PVOID P)
{
  CONTEND *c = (CONTEND *)P;
  c->Waited = KeWaitForSingleObject(&c->Go, Executive, KernelMode, FALSE, NULL);
}

static VOID TestThreads(VOID)
{
  kshim_case_begin("threads");
  CrossThreadRelease(TRUE);
  CONTEND c;
  RtlZeroMemory(&c, sizeof c);
  KeInitializeSpinLock(&c.Lock);
  KeInitializeEvent(&c.Go, NotificationEvent, FALSE);
  PVOID t1 = kshim_thread_start(Bump, &c), t2 = kshim_thread_start(Bump, &c), t3 = kshim_thread_start(WaitGo, &c);
  Bump(&c);
  KeSetEvent(&c.Go, 0, FALSE);
  kshim_thread_join(t1);
  kshim_thread_join(t2);
  kshim_thread_join(t3);
  CHECK(c.Plain == 15000, "sync: KSPIN_LOCK excludes 3 real threads (15000 unlocked increments, got %ld)", c.Plain);
  CHECK(c.Waited == STATUS_SUCCESS, "sync: a worker thread's KeWaitForSingleObject returns once another thread sets the event");
  kshim_case_end();
}

// ---- MMIO ----
// GPU MMU 地址空间 0 的一个寄存器模型：向 AS_COMMAND(0) 写 UPDATE 后 AS_STATUS(0) 的 ACTIVE 位保持 20 us。
typedef struct {
  ULONG64 BusyUntil;
} AS_MODEL;

static ULONG64 AsRead(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Stored)
{
  UNREFERENCED_PARAMETER(Width);
  const AS_MODEL *m = (const AS_MODEL *)Ctx;
  if (Pa == GPU_MMIO_PHYS + AS_STATUS(0)) return kshim_clock_now() < m->BusyUntil ? AS_STATUS_AS_ACTIVE : 0;
  return Stored;
}

static BOOLEAN AsWrite(PVOID Ctx, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  UNREFERENCED_PARAMETER(Width);
  AS_MODEL *m = (AS_MODEL *)Ctx;
  if (Pa == GPU_MMIO_PHYS + AS_COMMAND(0) && Value == AS_COMMAND_UPDATE) m->BusyUntil = kshim_clock_now() + 200;
  return TRUE;
}

// 驱动写法的缩影：换地址空间 0 的页表，先写 AS_TRANSTAB（64 位，先低后高）再发 UPDATE，轮询 AS_STATUS 直到不忙。
// CommandFirst 为 TRUE 是缺陷写法：先发 UPDATE，GPU 用到的是旧页表。
static ULONG AsUpdate(volatile UCHAR *Regs, ULONG64 Transtab, BOOLEAN CommandFirst)
{
  if (CommandFirst) WRITE_REGISTER_ULONG((volatile ULONG *)(Regs + AS_COMMAND(0)), AS_COMMAND_UPDATE);
  WRITE_REGISTER_ULONG((volatile ULONG *)(Regs + AS_TRANSTAB(0)), (ULONG)Transtab);
  WRITE_REGISTER_ULONG((volatile ULONG *)(Regs + AS_TRANSTAB(0) + 4), (ULONG)(Transtab >> 32));
  if (!CommandFirst) WRITE_REGISTER_ULONG((volatile ULONG *)(Regs + AS_COMMAND(0)), AS_COMMAND_UPDATE);
  ULONG polls = 0;
  while (polls < 1000 && (READ_REGISTER_ULONG((volatile ULONG *)(Regs + AS_STATUS(0))) & AS_STATUS_AS_ACTIVE)) {
    KeStallExecutionProcessor(1);
    polls++;
  }
  return polls;
}

static volatile UCHAR *MapGpu(AS_MODEL *Model)
{
  volatile UCHAR *win = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, AsRead, AsWrite, Model);
  PHYSICAL_ADDRESS pa;
  pa.QuadPart = GPU_MMIO_PHYS;
  volatile UCHAR *regs = (volatile UCHAR *)MmMapIoSpaceEx(pa, GPU_MMIO_SIZE, PAGE_READWRITE | PAGE_NOCACHE);
  CHECK(regs == win, "mmio: MmMapIoSpaceEx(GPU_MMIO_PHYS) returns the registered window");
  return regs;
}

static VOID TestMmio(VOID)
{
  kshim_case_begin("mmio");
  AS_MODEL model = { 0 };
  volatile UCHAR *regs = MapGpu(&model);
  ULONG64 t0 = kshim_clock_now();
  ULONG polls = AsUpdate(regs, 0x12345003ull, FALSE);
  ULONG64 transtab = GPU_MMIO_PHYS + AS_TRANSTAB(0), command = GPU_MMIO_PHYS + AS_COMMAND(0);
  CHECK(kshim_mmio_check_order(transtab, 0, command, AS_COMMAND_UPDATE), "mmio: AS_TRANSTAB(0) is written before AS_COMMAND(0) = UPDATE");
  kshim_mmio_assert_order(transtab, 0, command, AS_COMMAND_UPDATE);
  CHECK(!kshim_mmio_check_order(command, AS_COMMAND_UPDATE, transtab, 0), "mmio: the reverse order is reported as not satisfied");
  const KSHIM_MMIO_EVENT *e0 = kshim_mmio_trace_at(0);
  CHECK(e0 && e0->Write && e0->Pa == transtab && e0->Value == 0x12345003u && e0->Width == 4 && e0->Time == t0,
    "mmio: trace #0 is the 32-bit write of AS_TRANSTAB(0) low with its value and time");
  CHECK(polls == 20 && kshim_clock_now() == t0 + 200, "mmio: the AS_STATUS model stays busy for 20 us of virtual time (%lu polls)", polls);
  CHECK(kshim_mmio_trace_count() == 3 + 21, "mmio: 3 writes and 21 AS_STATUS reads traced (got %lu)", kshim_mmio_trace_count());
  CHECK(kshim_mmio_peek32(transtab) == 0x12345003u && kshim_mmio_find_write(transtab + 4, 0, 0) == 1, "mmio: writes land in the window array");
  // 预置值取开发板实测的 GPU_ID 0xA8670005（docs/kmd/diagnostics/hw-counters/platform.md）
  kshim_mmio_poke32(GPU_MMIO_PHYS + GPU_ID, 0xA8670005u);
  CHECK(READ_REGISTER_ULONG((volatile ULONG *)(regs + GPU_ID)) == 0xA8670005u && kshim_mmio_trace_count() == 25, "mmio: kshim_mmio_poke32 sets a value without a trace event");
  CHECK(MmGetPhysicalAddress((PVOID)(regs + GPU_CMD)).QuadPart == (LONGLONG)(GPU_MMIO_PHYS + GPU_CMD), "mmio: MmGetPhysicalAddress of a register is its PA");
  MmUnmapIoSpace((PVOID)regs, GPU_MMIO_SIZE);
  PHYSICAL_ADDRESS other;
  other.QuadPart = 0xFDD90000;   // 不在任何窗口内的物理地址
  CHECK(MmMapIoSpaceEx(other, 0x1000, PAGE_READWRITE | PAGE_NOCACHE) == NULL, "mmio: MmMapIoSpaceEx outside every window returns NULL");
  kshim_case_end();
}

// ---- 虚拟时钟与调度 ----
typedef struct {
  KTIMER Timer;
  KDPC Dpc;
  PIO_WORKITEM Wi;
  KEVENT *Signal;
  ULONG Fired;
  ULONG64 FiredAt[4];
  KIRQL DpcIrql;
  ULONG64 WorkAt;
  KIRQL WorkIrql;
} SCHED;

static KDEFERRED_ROUTINE OnTimer;
static IO_WORKITEM_ROUTINE OnWork;

static VOID OnTimer(PKDPC Dpc, PVOID Ctx, PVOID A1, PVOID A2)
{
  UNREFERENCED_PARAMETER(Dpc);
  UNREFERENCED_PARAMETER(A1);
  UNREFERENCED_PARAMETER(A2);
  SCHED *s = (SCHED *)Ctx;
  if (s->Fired < 4) s->FiredAt[s->Fired] = KeQueryInterruptTime();
  s->Fired++;
  s->DpcIrql = KeGetCurrentIrql();
  if (s->Wi) IoQueueWorkItem(s->Wi, OnWork, DelayedWorkQueue, s);
  if (s->Signal) KeSetEvent(s->Signal, 0, FALSE);
}

static VOID OnWork(PDEVICE_OBJECT Dev, PVOID Ctx)
{
  UNREFERENCED_PARAMETER(Dev);
  SCHED *s = (SCHED *)Ctx;
  s->WorkAt = KeQueryInterruptTime();
  s->WorkIrql = KeGetCurrentIrql();
}

static VOID InitSched(SCHED *S, TIMER_TYPE Type)
{
  RtlZeroMemory(S, sizeof *S);
  KeInitializeTimerEx(&S->Timer, Type);
  KeInitializeDpc(&S->Dpc, OnTimer, S);
}

static LARGE_INTEGER Ms(LONGLONG Ms)   // 相对时间：负值，100 ns 单位
{
  LARGE_INTEGER d;
  d.QuadPart = -Ms * 10000;
  return d;
}

static VOID TestClock(VOID)
{
  kshim_case_begin("clock");
  ULONG64 t0 = KeQueryInterruptTime();
  CHECK(t0 == KSHIM_CLOCK_START && t0 == kshim_clock_now(), "clock: KeQueryInterruptTime (wdm.h macro) reads the virtual clock");
  LARGE_INTEGER s0, s1, f;
  KeQuerySystemTime(&s0);
  KeStallExecutionProcessor(15);
  KeQuerySystemTime(&s1);
  CHECK(KeQueryInterruptTime() == t0 + 150 && s1.QuadPart - s0.QuadPart == 150, "clock: KeStallExecutionProcessor(15) advances interrupt and system time by 15 us");
  LARGE_INTEGER pc = KeQueryPerformanceCounter(&f);
  ULONG64 qpc = 0;
  ULONG64 precise = KeQueryInterruptTimePrecise(&qpc);
  CHECK(f.QuadPart == 10000000 && pc.QuadPart == (LONGLONG)(t0 + 150) && precise == qpc && precise == t0 + 150,
    "clock: KeQueryPerformanceCounter (10 MHz) and KeQueryInterruptTimePrecise follow the clock");
  LARGE_INTEGER ticks;
  kshim_clock_advance_us(1000000);
  KeQueryTickCount(&ticks);
  CHECK((ULONG64)ticks.QuadPart == kshim_clock_now() / KeQueryTimeIncrement(), "clock: KeQueryTickCount (wdm.h macro) counts 15.625 ms ticks");
  kshim_case_end();
}

static VOID TestTimers(VOID)
{
  kshim_case_begin("timers");
  ULONG64 t0 = kshim_clock_now();
  SCHED a, b;
  InitSched(&a, NotificationTimer);
  InitSched(&b, SynchronizationTimer);
  a.Wi = IoAllocateWorkItem((PDEVICE_OBJECT)&a);
  KeSetTimer(&a.Timer, Ms(25), &a.Dpc);
  KeSetTimer(&b.Timer, Ms(10), &b.Dpc);
  kshim_clock_advance_us(9999);
  CHECK(a.Fired == 0 && b.Fired == 0, "timers: nothing fires at 9.999 ms");
  kshim_clock_advance_us(1);
  CHECK(b.Fired == 1 && b.FiredAt[0] == t0 + 100000 && b.DpcIrql == DISPATCH_LEVEL && a.Fired == 0,
    "timers: the 10 ms timer fires at exactly 10 ms; its DPC runs at DISPATCH_LEVEL");
  kshim_clock_advance_us(14999);
  CHECK(a.Fired == 0, "timers: the 25 ms timer has not fired at 24.999 ms");
  kshim_clock_advance_us(1);
  CHECK(a.Fired == 1 && a.FiredAt[0] == t0 + 250000 && kshim_work_pending() == 1 && a.WorkAt == 0 && KeReadStateTimer(&a.Timer),
    "timers: the 25 ms timer fires at exactly 25 ms; the work item its DPC queued waits to be stepped");
  kshim_clock_advance_us(500);
  CHECK(kshim_work_run(0) && a.WorkAt == t0 + 255000 && a.WorkIrql == PASSIVE_LEVEL, "timers: the stepped work item runs at PASSIVE_LEVEL at 25.5 ms");
  IoFreeWorkItem(a.Wi);
  a.Wi = NULL;

  // 一次推进跨过多个到期时刻：按到期先后逐个触发，触发时时钟恰为各自的到期时刻。
  ULONG64 t1 = kshim_clock_now();
  a.Fired = b.Fired = 0;
  KeSetTimer(&a.Timer, Ms(5), &a.Dpc);
  KeSetTimerEx(&b.Timer, Ms(3), 4, &b.Dpc);   // 3 ms 后到期，此后每 4 ms
  kshim_clock_advance_us(12000);
  CHECK(b.Fired == 3 && b.FiredAt[0] == t1 + 30000 && b.FiredAt[1] == t1 + 70000 && b.FiredAt[2] == t1 + 110000 &&
    a.Fired == 1 && a.FiredAt[0] == t1 + 50000 && kshim_clock_now() == t1 + 120000,
    "timers: one 12 ms advance fires 3 ms, 5 ms, 7 ms, 11 ms in order at their exact times");
  CHECK(KeCancelTimer(&b.Timer) && !KeCancelTimer(&b.Timer) && !KeCancelTimer(&a.Timer), "timers: KeCancelTimer reports whether the timer was armed");

  // 睡眠期间到期的定时器在睡眠中触发；单线程的等待推进到置位它的 DPC 为止。
  ULONG64 t2 = kshim_clock_now();
  a.Fired = 0;
  KeSetTimer(&a.Timer, Ms(2), &a.Dpc);
  LARGE_INTEGER d = Ms(5);
  KeDelayExecutionThread(KernelMode, FALSE, &d);
  CHECK(a.Fired == 1 && a.FiredAt[0] == t2 + 20000 && kshim_clock_now() == t2 + 50000, "timers: KeDelayExecutionThread(5 ms) fires the 2 ms timer inside the sleep");
  KEVENT ev;
  KeInitializeEvent(&ev, NotificationEvent, FALSE);
  a.Signal = &ev;
  KeSetTimer(&a.Timer, Ms(7), &a.Dpc);
  ULONG64 t3 = kshim_clock_now();
  NTSTATUS st = KeWaitForSingleObject(&ev, Executive, KernelMode, FALSE, NULL);
  CHECK(st == STATUS_SUCCESS && kshim_clock_now() == t3 + 70000, "timers: waiting on an event set by a 7 ms timer DPC returns at exactly 7 ms");
  KeSetTimer(&b.Timer, Ms(3), NULL);
  CHECK(KeWaitForSingleObject(&b.Timer, Executive, KernelMode, FALSE, NULL) == STATUS_SUCCESS && kshim_clock_now() == t3 + 100000 && !KeReadStateTimer(&b.Timer),
    "timers: waiting on a SynchronizationTimer returns when it expires and resets it");
  KeClearEvent(&ev);
  d = Ms(1);
  CHECK(KeWaitForSingleObject(&ev, Executive, KernelMode, FALSE, &d) == STATUS_TIMEOUT && kshim_clock_now() == t3 + 110000,
    "timers: a 1 ms timeout on an unsignaled event returns STATUS_TIMEOUT after exactly 1 ms");
  a.Signal = NULL;
  ULONG before = a.Fired;
  CHECK(KeInsertQueueDpc(&a.Dpc, NULL, NULL) && !KeInsertQueueDpc(&a.Dpc, NULL, NULL), "timers: KeInsertQueueDpc refuses a DPC that is already queued");
  KeFlushQueuedDpcs();
  CHECK(a.Fired == before + 1, "timers: KeFlushQueuedDpcs runs the queued DPC once");
  kshim_case_end();
}

static EXT_CALLBACK OnExTimer;

static VOID OnExTimer(PEX_TIMER Timer, PVOID Ctx)
{
  UNREFERENCED_PARAMETER(Timer);
  SCHED *s = (SCHED *)Ctx;
  if (s->Fired < 4) s->FiredAt[s->Fired] = KeQueryInterruptTime();
  s->Fired++;
  s->DpcIrql = KeGetCurrentIrql();
}

// EX_TIMER（group.c 以 ExSetTimer(Eng->AckTimer, -10000, 0, NULL) 等 1 ms）与 KeWaitForMultipleObjects。
static VOID TestExTimerAndWaitMany(VOID)
{
  kshim_case_begin("ex-timer");
  SCHED s;
  RtlZeroMemory(&s, sizeof s);
  ULONG64 t0 = kshim_clock_now();
  PEX_TIMER et = ExAllocateTimer(OnExTimer, &s, EX_TIMER_HIGH_RESOLUTION);
  ExSetTimer(et, -10000, 0, NULL);
  kshim_clock_advance_us(999);
  CHECK(et && s.Fired == 0, "ex-timer: ExSetTimer(-10000) has not fired at 0.999 ms");
  kshim_clock_advance_us(1);
  CHECK(s.Fired == 1 && s.FiredAt[0] == t0 + 10000 && s.DpcIrql == DISPATCH_LEVEL, "ex-timer: the callback runs at exactly 1 ms at DISPATCH_LEVEL");
  ULONG64 t1 = kshim_clock_now();
  s.Fired = 0;
  ExSetTimer(et, -5000, 20000, NULL);   // 0.5 ms 后到期，此后每 2 ms
  kshim_clock_advance_us(4500);
  CHECK(s.Fired == 3 && s.FiredAt[0] == t1 + 5000 && s.FiredAt[1] == t1 + 25000 && s.FiredAt[2] == t1 + 45000,
    "ex-timer: a periodic ExSetTimer (period 2 ms in 100 ns units) fires at 0.5, 2.5, 4.5 ms");
  CHECK(ExDeleteTimer(et, TRUE, FALSE, NULL), "ex-timer: ExDeleteTimer(Cancel TRUE) reports the periodic timer was set");

  KEVENT ev;
  KTIMER tm;
  KeInitializeEvent(&ev, NotificationEvent, FALSE);
  KeInitializeTimer(&tm);
  KeSetTimer(&tm, Ms(4), NULL);
  PVOID objs[2] = { &ev, &tm };
  ULONG64 t2 = kshim_clock_now();
  NTSTATUS st = KeWaitForMultipleObjects(2, objs, WaitAny, Executive, KernelMode, FALSE, NULL, NULL);
  CHECK(st == STATUS_WAIT_1 && kshim_clock_now() == t2 + 40000, "wait: WaitAny on (event, 4 ms timer) returns STATUS_WAIT_1 at exactly 4 ms");
  LARGE_INTEGER d = Ms(2);
  st = KeWaitForMultipleObjects(2, objs, WaitAll, Executive, KernelMode, FALSE, &d, NULL);
  CHECK(st == STATUS_TIMEOUT && kshim_clock_now() == t2 + 60000, "wait: WaitAll times out after 2 ms while the event stays unsignaled");
  KeSetEvent(&ev, 0, FALSE);
  st = KeWaitForMultipleObjects(2, objs, WaitAll, Executive, KernelMode, FALSE, NULL, NULL);
  CHECK(st == STATUS_SUCCESS && kshim_clock_now() == t2 + 60000, "wait: WaitAll returns at once when both objects are signaled");
  kshim_case_end();
}

typedef struct {
  ULONG Order[3];
  ULONG N;
} ORDER;

typedef struct {
  ORDER *Log;
  ULONG Id;
} STEP;

static IO_WORKITEM_ROUTINE OnStep;

static VOID OnStep(PDEVICE_OBJECT Dev, PVOID Ctx)
{
  UNREFERENCED_PARAMETER(Dev);
  STEP *s = (STEP *)Ctx;
  s->Log->Order[s->Log->N++] = s->Id;
}

static VOID TestWorkOrder(VOID)
{
  kshim_case_begin("work-order");
  ORDER log = { { 0 }, 0 };
  STEP steps[3];
  PIO_WORKITEM wi[3];
  for (ULONG i = 0; i < 3; i++) {
    steps[i].Log = &log;
    steps[i].Id = i;
    wi[i] = IoAllocateWorkItem((PDEVICE_OBJECT)&log);
    IoQueueWorkItem(wi[i], OnStep, DelayedWorkQueue, &steps[i]);
  }
  CHECK(kshim_work_pending() == 3 && log.N == 0, "work: three queued work items wait to be stepped");
  BOOLEAN r2 = kshim_work_run(2), r0 = kshim_work_run(0), rLast = kshim_work_run(0), rNone = kshim_work_run(0);
  CHECK(r2 && r0 && rLast && !rNone && log.N == 3 && log.Order[0] == 2 && log.Order[1] == 0 && log.Order[2] == 1,
    "work: stepping indexes 2, 0, 0 runs the items in the order 2, 0, 1");
  for (ULONG i = 0; i < 3; i++) IoFreeWorkItem(wi[i]);
  kshim_fail_alloc_at(1);
  CHECK(IoAllocateWorkItem((PDEVICE_OBJECT)&log) == NULL, "work: kshim_fail_alloc_at(1) fails IoAllocateWorkItem");
  kshim_case_end();
}

// ---- 死亡用例：Defect 为 FALSE 时是正确写法，须安然结束；为 TRUE 时须被 ASan 或 kshim 抓住 ----
static VOID DeathUaf(BOOLEAN Defect)
{
  volatile UCHAR *p = (volatile UCHAR *)ExAllocatePool2(POOL_FLAG_NON_PAGED, 32, TAG_TEST);
  p[3] = 1;
  if (!Defect) g_sink = p[3];
  ExFreePool((PVOID)p);
  if (Defect) g_sink = p[3];   // 释放后读
}

static VOID DeathLeak(BOOLEAN Defect)
{
  PVOID p = ExAllocatePool2(POOL_FLAG_NON_PAGED, 48, GPU_POOL_TAG);
  if (!Defect) ExFreePool(p);
}

static VOID DeathIrql(BOOLEAN Defect)
{
  KSPIN_LOCK l;
  KIRQL o;
  KeInitializeSpinLock(&l);
  KeAcquireSpinLock(&l, &o);
  PVOID p = ExAllocatePool2(Defect ? POOL_FLAG_PAGED : POOL_FLAG_NON_PAGED, 64, TAG_TEST);   // 持自旋锁时分配分页池
  KeReleaseSpinLock(&l, o);
  ExFreePool(p);
}

static VOID DeathPagedTouch(BOOLEAN Defect)
{
  KSPIN_LOCK l;
  KIRQL o;
  volatile UCHAR *pg = (volatile UCHAR *)ExAllocatePool2(POOL_FLAG_PAGED, 16, TAG_TEST);
  volatile UCHAR *np = (volatile UCHAR *)ExAllocatePool2(POOL_FLAG_NON_PAGED, 16, TAG_TEST);
  KeInitializeSpinLock(&l);
  KeAcquireSpinLock(&l, &o);
  g_sink = Defect ? pg[0] : np[0];   // 在 DISPATCH_LEVEL 读分页池
  KeReleaseSpinLock(&l, o);
  ExFreePool((PVOID)pg);
  ExFreePool((PVOID)np);
}

static VOID LockPair(PKSPIN_LOCK First, PKSPIN_LOCK Then)
{
  KIRQL o1, o2;
  KeAcquireSpinLock(First, &o1);
  KeAcquireSpinLock(Then, &o2);
  KeReleaseSpinLock(Then, o2);
  KeReleaseSpinLock(First, o1);
}

static VOID DeathLockOrder(BOOLEAN Defect)
{
  KSPIN_LOCK a, b;
  KeInitializeSpinLock(&a);
  KeInitializeSpinLock(&b);
  kshim_lock_name(&a, "DevLock");
  kshim_lock_name(&b, "QueueLock");
  LockPair(&a, &b);
  if (Defect) LockPair(&b, &a);   // 另一处按相反次序取同两把锁
  else LockPair(&a, &b);
}

static VOID DeathMmioOrder(BOOLEAN Defect)
{
  AS_MODEL model = { 0 };
  volatile UCHAR *regs = MapGpu(&model);
  AsUpdate(regs, 0x2000003ull, Defect);
  kshim_mmio_assert_order(GPU_MMIO_PHYS + AS_TRANSTAB(0), 0, GPU_MMIO_PHYS + AS_COMMAND(0), AS_COMMAND_UPDATE);
  MmUnmapIoSpace((PVOID)regs, GPU_MMIO_SIZE);
}

static VOID DeathRecursion(BOOLEAN Defect)
{
  FAST_MUTEX fm;
  ExInitializeFastMutex(&fm);
  kshim_lock_name(&fm, "ConfigMutex");
  ExAcquireFastMutex(&fm);
  if (Defect) ExAcquireFastMutex(&fm);   // FAST_MUTEX 不可递归
  ExReleaseFastMutex(&fm);
}

static VOID DeathHeldAtEnd(BOOLEAN Defect)
{
  KSPIN_LOCK l;
  KIRQL o;
  KeInitializeSpinLock(&l);
  KeAcquireSpinLock(&l, &o);
  if (!Defect) KeReleaseSpinLock(&l, o);   // 缺陷：出错路径忘了放锁
}

static VOID DeathEresourceOwner(BOOLEAN Defect) { CrossThreadRelease(!Defect); }

static VOID DeathMdlUnmapped(BOOLEAN Defect)
{
  PHYSICAL_ADDRESS lo, hi, skip;
  lo.QuadPart = 0;
  hi.QuadPart = GPU_POOL_MAX_PA;
  skip.QuadPart = 0;
  PMDL m = MmAllocatePagesForMdlEx(lo, hi, skip, PAGE_SIZE, MmCached, 0);
  volatile UCHAR *va = (volatile UCHAR *)MmGetSystemAddressForMdlSafe(m, NormalPagePriority);
  va[0] = 1;
  if (!Defect) g_sink = va[0];
  MmUnmapLockedPages((PVOID)va, m);
  if (Defect) g_sink = va[0];   // 解除映射后经旧地址读
  MmFreePagesFromMdl(m);
  ExFreePool(m);
}

// 页由 VidMm 持有：手工填 PFN 并借 MDL_PAGES_LOCKED 说明"这些页已锁"，页其实没锁住——映射照建，锁不保证物理页
// 还在，映射随即悬空（Driver Verifier 0xC4 参数 0x85）。要映射就自己锁住（MmProbeAndLockPages）。
static VOID DeathMdlBorrowedLock(BOOLEAN Defect)
{
  PHYSICAL_ADDRESS lo, hi, skip;
  lo.QuadPart = 0;
  hi.QuadPart = GPU_POOL_MAX_PA;
  skip.QuadPart = 0;
  PMDL v = MmAllocatePagesForMdlEx(lo, hi, skip, PAGE_SIZE, MmCached, 0);
  volatile UCHAR *va = (volatile UCHAR *)MmGetSystemAddressForMdlSafe(v, NormalPagePriority);
  PMDL m = IoAllocateMdl((PVOID)va, PAGE_SIZE, FALSE, FALSE, NULL);
  MmGetMdlPfnArray(m)[0] = MmGetMdlPfnArray(v)[0];
  if (!Defect) MmProbeAndLockPages(m, KernelMode, IoReadAccess);
  MmUnmapLockedPages((PVOID)va, v);                       // 页仍由 VidMm 持有，没有系统映射
  if (Defect) m->MdlFlags |= MDL_PAGES_LOCKED;            // 缺陷：页没有锁住，只是借了标志
  volatile UCHAR *map = (volatile UCHAR *)MmMapLockedPagesSpecifyCache(m, KernelMode, MmCached, NULL, FALSE, NormalPagePriority);
  map[0] = 1;
  g_sink = map[0];
  MmUnmapLockedPages((PVOID)map, m);
  if (Defect) m->MdlFlags &= ~MDL_PAGES_LOCKED;           // 拿掉借来的标志，IoFreeMdl 才不报"页还锁着"
  else MmUnlockPages(m);
  IoFreeMdl(m);
  MmFreePagesFromMdl(v);
  ExFreePool(v);
}

// 锁住的页在 VidMm 归还、最后一个 MmUnlockPages 之后才真正释放：此后经 VidMm 的原地址访问即 ASan 报错。
static VOID DeathPagesAfterUnlock(BOOLEAN Defect)
{
  PHYSICAL_ADDRESS lo, hi, skip;
  lo.QuadPart = 0;
  hi.QuadPart = GPU_POOL_MAX_PA;
  skip.QuadPart = 0;
  PMDL v = MmAllocatePagesForMdlEx(lo, hi, skip, PAGE_SIZE, MmCached, 0);
  volatile UCHAR *va = (volatile UCHAR *)MmGetSystemAddressForMdlSafe(v, NormalPagePriority);
  va[0] = 1;
  PMDL m = IoAllocateMdl((PVOID)va, PAGE_SIZE, FALSE, FALSE, NULL);
  MmProbeAndLockPages(m, KernelMode, IoReadAccess);
  MmUnmapLockedPages((PVOID)va, v);
  MmFreePagesFromMdl(v);   // 页还锁着：只记待释放
  ExFreePool(v);
  MmUnlockPages(m);        // 最后一个锁引用：宿主内存现在才释放
  IoFreeMdl(m);
  if (Defect) g_sink = va[0];   // 解锁释放后经 VidMm 的原地址读
}

// IoAllocateMdl 已初始化 MDL 头，再 MmInitializeMdl 会把 MdlFlags 清零、冲掉分配类标志，IoFreeMdl 把它还错地方。
static VOID DeathMdlReinit(BOOLEAN Defect)
{
  UCHAR *buf = (UCHAR *)ExAllocatePool2(POOL_FLAG_NON_PAGED, PAGE_SIZE, TAG_TEST);
  PMDL m = IoAllocateMdl(buf, PAGE_SIZE, FALSE, FALSE, NULL);
  if (Defect) MmInitializeMdl(m, buf, PAGE_SIZE);   // 缺陷：重新初始化已分配的 MDL
  IoFreeMdl(m);
  ExFreePoolWithTag(buf, TAG_TEST);
}

// 按 VA 的缓存维护要在映射还在时做：VidMm 撤掉映射之后再经旧地址清理，真机上是对无效地址做 DC CIVAC（数据中止）。
static VOID DeathDcCleanUnmapped(BOOLEAN Defect)
{
  PHYSICAL_ADDRESS lo, hi, skip;
  lo.QuadPart = 0;
  hi.QuadPart = GPU_POOL_MAX_PA;
  skip.QuadPart = 0;
  PMDL v = MmAllocatePagesForMdlEx(lo, hi, skip, PAGE_SIZE, MmWriteCombined, 0);
  PUCHAR va = (PUCHAR)MmMapLockedPagesSpecifyCache(v, KernelMode, MmWriteCombined, NULL, FALSE, NormalPagePriority);
  va[0] = 1;
  if (!Defect) KeInvalidateRangeAllCaches(va, 8);   // 映射还在：清理落在这页上
  MmUnmapLockedPages(va, v);
  if (Defect) KeInvalidateRangeAllCaches(va, 8);    // 缺陷：映射已撤，经旧地址清理
  MmFreePagesFromMdl(v);
  ExFreePool(v);
}

static VOID DeathTimerFreed(BOOLEAN Defect)
{
  SCHED *s = (SCHED *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(SCHED), TAG_TEST);
  InitSched(s, NotificationTimer);
  KeSetTimer(&s->Timer, Ms(25), &s->Dpc);
  if (!Defect) KeCancelTimer(&s->Timer);   // 缺陷：释放前没有取消定时器
  ExFreePool(s);
}

// 调用名字以 Locked 结尾的函数之前没取锁：入口的 RkgLockAssertHeld（rk3588gpu.h）报违例。
static VOID DeathLockNotHeld(BOOLEAN Defect)
{
  RKG_LOCK l;
  RkgLockInit(&l);
  kshim_lock_name(&l, "SchedLock");
  if (!Defect) RkgLockAcquire(&l);   // 缺陷：没取锁就调
  RkgLockAssertHeld(&l);
  if (!Defect) RkgLockRelease(&l);
}

// 要求独占的入口（RkgHwGateAssertExclusive）遇到只共享持有的 ERESOURCE。
static VOID DeathLockHeldShared(BOOLEAN Defect)
{
  ERESOURCE r;
  ExInitializeResourceLite(&r);
  kshim_lock_name(&r, "HwGate");
  KeEnterCriticalRegion();
  if (Defect) (VOID)ExAcquireResourceSharedLite(&r, TRUE);      // 缺陷：只取了共享
  else (VOID)ExAcquireResourceExclusiveLite(&r, TRUE);
  kshim_lock_assert_held(&r, TRUE, __FUNCTION__, "&r");
  ExReleaseResourceLite(&r);
  KeLeaveCriticalRegion();
  ExDeleteResourceLite(&r);
}

static VOID DeathWaitForever(BOOLEAN Defect)
{
  KEVENT ev;
  KeInitializeEvent(&ev, NotificationEvent, FALSE);
  if (!Defect) KeSetEvent(&ev, 0, FALSE);   // 缺陷：没有任何一方会置位事件
  KeWaitForSingleObject(&ev, Executive, KernelMode, FALSE, NULL);
}

typedef struct {
  const char *Name;
  VOID (*Fn)(BOOLEAN Defect);
  int Exit;            // 带缺陷时的退出码：1 为 ASan 报错，KSHIM_EXIT_VIOLATION 为 kshim 违例
  const char *Expect;  // 带缺陷时输出中须有的文字
} DEATH;

static const DEATH kDeath[] = {
  { "uaf",               DeathUaf,            1, "AddressSanitizer: heap-use-after-free" },
  { "leak",              DeathLeak,           KSHIM_EXIT_VIOLATION, "KSHIM-LEAK: case end: 1 block(s), 48 bytes not freed" },
  { "irql-passive-api",  DeathIrql,           KSHIM_EXIT_VIOLATION, "KSHIM-VERIFIER: IRQL: ExAllocatePool2(POOL_FLAG_PAGED) called at IRQL 2 (DISPATCH_LEVEL)" },
  { "paged-at-dispatch", DeathPagedTouch,     1, "AddressSanitizer: use-after-poison" },
  { "lock-order",        DeathLockOrder,      KSHIM_EXIT_VIOLATION, "KSHIM-VERIFIER: lock order: KeAcquireSpinLock: thread 1 acquires KSPIN_LOCK 'DevLock'" },
  { "mmio-order",        DeathMmioOrder,      KSHIM_EXIT_VIOLATION, "KSHIM-MMIO: order: write PA 0xfb002400" },
  { "recursion",         DeathRecursion,      KSHIM_EXIT_VIOLATION, "KSHIM-VERIFIER: recursive acquire: ExAcquireFastMutex: thread 1 acquires FAST_MUTEX 'ConfigMutex'" },
  { "held-at-end",       DeathHeldAtEnd,      KSHIM_EXIT_VIOLATION, "KSHIM-VERIFIER: case end: thread 1 still holds 1 lock(s)" },
  { "eresource-owner",   DeathEresourceOwner, KSHIM_EXIT_VIOLATION, "KSHIM-VERIFIER: release by non-owner: ExReleaseResourceLite: thread" },
  { "mdl-unmapped",      DeathMdlUnmapped,    1, "AddressSanitizer: use-after-poison" },
  { "mdl-map-unlocked",  DeathMdlBorrowedLock, KSHIM_EXIT_VIOLATION,
    "KSHIM-VERIFIER: MDL: MmMapLockedPages called to map, but the caller hasn't locked down the MDL pages" },
  { "pages-after-unlock", DeathPagesAfterUnlock, 1, "AddressSanitizer: heap-use-after-free" },
  { "dc-clean-unmapped", DeathDcCleanUnmapped, KSHIM_EXIT_VIOLATION,
    "KSHIM-VERIFIER: KeInvalidateRangeAllCaches(" },
  { "mdl-reinit",        DeathMdlReinit,      KSHIM_EXIT_VIOLATION,
    "KSHIM-VERIFIER: MDL: IoFreeMdl(" },
  { "timer-freed",       DeathTimerFreed,     KSHIM_EXIT_VIOLATION, "KSHIM-VERIFIER: freeing pool: ExFreePoolWithTag frees" },
  { "wait-forever",      DeathWaitForever,    KSHIM_EXIT_VIOLATION, "KSHIM-VERIFIER: deadlock: KeWaitForSingleObject: thread 1 waits forever" },
  { "lock-not-held",     DeathLockNotHeld,    KSHIM_EXIT_VIOLATION, "KSHIM-VERIFIER: lock not held: DeathLockNotHeld requires &l (" },
  { "lock-held-shared",  DeathLockHeldShared, KSHIM_EXIT_VIOLATION, "KSHIM-VERIFIER: lock held shared: DeathLockHeldShared requires &r (ERESOURCE 'HwGate'" },
};

static int RunDeath(const char *Name, const char *Mode)
{
  BOOLEAN defect = strcmp(Mode, "defect") == 0;
  if (!defect && strcmp(Mode, "clean") != 0) { printf("death mode must be clean or defect, got '%s'\n", Mode); return 2; }
  for (ULONG i = 0; i < ARRAYSIZE(kDeath); i++) {
    if (strcmp(kDeath[i].Name, Name) != 0) continue;
    char cname[64];
    snprintf(cname, sizeof cname, "death-%s-%s", Name, Mode);
    kshim_case_begin(cname);
    kDeath[i].Fn(defect);
    kshim_case_end();
    printf("DEATH %s %s: survived\n", Name, Mode);
    return 0;
  }
  printf("unknown death case '%s'\n", Name);
  return 2;
}

int main(int argc, char **argv)
{
  setvbuf(stdout, NULL, _IONBF, 0);   // 与 ASan 写到 stderr 的报告按先后交错
  if (argc == 2 && strcmp(argv[1], "--list-death") == 0) {
    for (ULONG i = 0; i < ARRAYSIZE(kDeath); i++) printf("%s\t%d\t%s\n", kDeath[i].Name, kDeath[i].Exit, kDeath[i].Expect);
    return 0;
  }
  if (argc == 4 && strcmp(argv[1], "--death") == 0) return RunDeath(argv[2], argv[3]);
  if (argc != 1) {
    printf("usage: test_kshim_self [--list-death | --death <name> clean|defect]\n");
    return 2;
  }
  TestPool();
  TestMdl();
  TestCopyAndProbe();
  TestPagesLocked();
  TestPagesLockedTwice();
  TestCacheObserve();
  TestIrqlAndSpin();
  TestMutexes();
  TestLockAssertHeld();
  TestThreads();
  TestMmio();
  TestClock();
  TestTimers();
  TestExTimerAndWaitMany();
  TestWorkOrder();
  printf("test_kshim_self: %lu ok, %lu FAIL\n", g_ok, g_bad);
  printf("RESULT: %s\n", g_bad ? "FAIL" : "PASS");
  return g_bad ? 1 : 0;
}
