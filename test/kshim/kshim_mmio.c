// kshim_mmio.c：虚拟 MMIO。测试按物理地址登记窗口（一段页对齐的宿主数组，可另挂读写回调），MmMapIoSpaceEx 对窗口内的
// 物理地址返回数组中的对应地址；生产代码的 READ_REGISTER_* / WRITE_REGISTER_*（kshim_wdk.h 改接到这里）按宿主地址
// 找到窗口，先记一条轨迹，再交回调或读写数组。轨迹按物理地址记录，测试据此断言寄存器的写入次序。
// 访问不在任何窗口内的地址、未按宽度对齐的访问都报违例：真实硬件上它们是总线错误或访问违例。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：TST-HOST-KMD
#include "kshim.h"
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define KSHIM_MAX_WINDOWS  32
#define KSHIM_MAX_MAPPINGS 64

typedef struct {
  char Name[24];
  ULONG64 Pa;
  SIZE_T Size;
  volatile UCHAR *Va;
  KSHIM_MMIO_READ_FN *Rd;
  KSHIM_MMIO_WRITE_FN *Wr;
  PVOID Ctx;
} KSHIM_WINDOW;

typedef struct {
  PVOID Va;
  SIZE_T Size;
  ULONG64 Pa;
} KSHIM_MAPPING;

static KSHIM_WINDOW g_win[KSHIM_MAX_WINDOWS];
static ULONG g_nwin;
static KSHIM_MAPPING g_map[KSHIM_MAX_MAPPINGS];
static ULONG g_nmap;
static KSHIM_MMIO_EVENT *g_trace;
static ULONG g_ntrace, g_captrace;
static ULONG g_nmap_total;               // 本用例里 MmMapIoSpaceEx 成功映射的累计次数（用例结束清）

volatile UCHAR *kshim_mmio_add(const char *Name, ULONG64 Pa, SIZE_T Size, KSHIM_MMIO_READ_FN *Rd, KSHIM_MMIO_WRITE_FN *Wr, PVOID Ctx)
{
  kshim_big_lock();
  if (g_nwin == KSHIM_MAX_WINDOWS) kshim_fail("MMIO", "window: too many windows (%d) adding '%s'", KSHIM_MAX_WINDOWS, Name);
  for (ULONG i = 0; i < g_nwin; i++) {
    if (Pa < g_win[i].Pa + g_win[i].Size && g_win[i].Pa < Pa + Size) {
      kshim_fail("MMIO", "window: '%s' PA 0x%llx+0x%Ix overlaps '%s' PA 0x%llx+0x%Ix", Name, Pa, Size, g_win[i].Name, g_win[i].Pa, g_win[i].Size);
    }
  }
  SIZE_T bytes = ROUND_TO_PAGES(Size);
  volatile UCHAR *va = (volatile UCHAR *)_aligned_malloc(bytes, PAGE_SIZE);
  if (!va) kshim_fail("MMIO", "window: host _aligned_malloc(%Iu) failed for '%s'", bytes, Name);
  memset((void *)va, 0, bytes);
  KSHIM_WINDOW *w = &g_win[g_nwin++];
  snprintf(w->Name, sizeof w->Name, "%s", Name);
  w->Pa = Pa;
  w->Size = Size;
  w->Va = va;
  w->Rd = Rd;
  w->Wr = Wr;
  w->Ctx = Ctx;
  kshim_big_unlock();
  return va;
}

static KSHIM_WINDOW *WindowOfVa(const volatile void *Va)
{
  for (ULONG i = 0; i < g_nwin; i++) {
    if ((const volatile UCHAR *)Va >= g_win[i].Va && (const volatile UCHAR *)Va < g_win[i].Va + g_win[i].Size) return &g_win[i];
  }
  return NULL;
}

static KSHIM_WINDOW *WindowOfPa(ULONG64 Pa, SIZE_T Size)
{
  for (ULONG i = 0; i < g_nwin; i++) {
    if (Pa >= g_win[i].Pa && Pa + Size <= g_win[i].Pa + g_win[i].Size) return &g_win[i];
  }
  return NULL;
}

ULONG64 kshim_mmio_pa_of(const VOID *Va, BOOLEAN *Found)
{
  kshim_big_lock();
  KSHIM_WINDOW *w = WindowOfVa(Va);
  ULONG64 pa = w ? w->Pa + (ULONG64)((const volatile UCHAR *)Va - w->Va) : 0;
  kshim_big_unlock();
  *Found = w != NULL;
  return pa;
}

static ULONG64 LoadN(const volatile UCHAR *P, ULONG Width)
{
  switch (Width) {
  case 1: return *P;
  case 2: return *(const volatile USHORT *)P;
  case 4: return *(const volatile ULONG *)P;
  default: return *(const volatile ULONG64 *)P;
  }
}

static VOID StoreN(volatile UCHAR *P, ULONG Width, ULONG64 V)
{
  switch (Width) {
  case 1: *P = (UCHAR)V; break;
  case 2: *(volatile USHORT *)P = (USHORT)V; break;
  case 4: *(volatile ULONG *)P = (ULONG)V; break;
  default: *(volatile ULONG64 *)P = V; break;
  }
}

static VOID Record(ULONG64 Pa, ULONG Width, BOOLEAN Write, ULONG64 Value)
{
  if (g_ntrace == g_captrace) {
    ULONG cap = g_captrace ? g_captrace * 2 : 4096;
    KSHIM_MMIO_EVENT *nt = (KSHIM_MMIO_EVENT *)realloc(g_trace, cap * sizeof *nt);
    if (!nt) kshim_fail("MMIO", "trace: out of host memory at %lu events", g_ntrace);
    g_trace = nt;
    g_captrace = cap;
  }
  KSHIM_MMIO_EVENT *e = &g_trace[g_ntrace++];
  e->Pa = Pa;
  e->Value = Value;
  e->Time = kshim_clock_now();
  e->Width = (UCHAR)Width;
  e->Write = Write;
}

// 找窗口并核对对齐，返回窗口的快照（回调在全局锁之外调用）。
static KSHIM_WINDOW Locate(const volatile void *Va, ULONG Width, const char *Op, ULONG64 *Pa)
{
  kshim_big_lock();
  KSHIM_WINDOW *w = WindowOfVa(Va);
  if (!w) kshim_fail("MMIO", "access: register %s of %p (width %lu) is in no MMIO window", Op, Va, Width);
  if (((ULONG_PTR)Va & (Width - 1)) || (const volatile UCHAR *)Va + Width > w->Va + w->Size) {
    kshim_fail("MMIO", "access: register %s of %p (width %lu) in '%s' is misaligned or crosses the window end", Op, Va, Width, w->Name);
  }
  KSHIM_WINDOW snap = *w;
  kshim_big_unlock();
  *Pa = snap.Pa + (ULONG64)((const volatile UCHAR *)Va - snap.Va);
  return snap;
}

ULONG64 kshim_mmio_read(const volatile void *Va, ULONG Width)
{
  ULONG64 pa;
  KSHIM_WINDOW w = Locate(Va, Width, "read", &pa);
  ULONG64 v = LoadN((const volatile UCHAR *)Va, Width);
  if (w.Rd) v = w.Rd(w.Ctx, pa, Width, v);
  kshim_big_lock();
  Record(pa, Width, FALSE, v);
  kshim_big_unlock();
  return v;
}

VOID kshim_mmio_write(volatile void *Va, ULONG Width, ULONG64 Value)
{
  ULONG64 pa;
  KSHIM_WINDOW w = Locate(Va, Width, "write", &pa);
  kshim_big_lock();
  Record(pa, Width, TRUE, Value);
  kshim_big_unlock();
  if (!w.Wr || w.Wr(w.Ctx, pa, Width, Value)) StoreN((volatile UCHAR *)Va, Width, Value);
}

VOID kshim_mmio_poke32(ULONG64 Pa, ULONG Value)
{
  kshim_big_lock();
  KSHIM_WINDOW *w = WindowOfPa(Pa, 4);
  if (!w) kshim_fail("MMIO", "poke: PA 0x%llx is in no MMIO window", Pa);
  StoreN(w->Va + (Pa - w->Pa), 4, Value);
  kshim_big_unlock();
}

ULONG kshim_mmio_peek32(ULONG64 Pa)
{
  kshim_big_lock();
  KSHIM_WINDOW *w = WindowOfPa(Pa, 4);
  if (!w) kshim_fail("MMIO", "peek: PA 0x%llx is in no MMIO window", Pa);
  ULONG v = (ULONG)LoadN(w->Va + (Pa - w->Pa), 4);
  kshim_big_unlock();
  return v;
}

ULONG kshim_mmio_trace_count(VOID) { return g_ntrace; }
const KSHIM_MMIO_EVENT *kshim_mmio_trace_at(ULONG Index) { return Index < g_ntrace ? &g_trace[Index] : NULL; }
VOID kshim_mmio_trace_clear(VOID) { kshim_big_lock(); g_ntrace = 0; kshim_big_unlock(); }

LONG kshim_mmio_find_write(ULONG64 Pa, ULONG64 Mask, ULONG From)
{
  for (ULONG i = From; i < g_ntrace; i++) {
    const KSHIM_MMIO_EVENT *e = &g_trace[i];
    if (e->Write && e->Pa == Pa && (!Mask || (e->Value & Mask))) return (LONG)i;
  }
  return -1;
}

BOOLEAN kshim_mmio_check_order(ULONG64 PaA, ULONG64 MaskA, ULONG64 PaB, ULONG64 MaskB)
{
  LONG a = kshim_mmio_find_write(PaA, MaskA, 0), b = kshim_mmio_find_write(PaB, MaskB, 0);
  return a >= 0 && b >= 0 && a < b;
}

VOID kshim_mmio_assert_order(ULONG64 PaA, ULONG64 MaskA, ULONG64 PaB, ULONG64 MaskB)
{
  LONG a = kshim_mmio_find_write(PaA, MaskA, 0), b = kshim_mmio_find_write(PaB, MaskB, 0);
  if (a >= 0 && b >= 0 && a < b) return;
  char ea[64] = "never written", eb[64] = "never written";
  if (a >= 0) snprintf(ea, sizeof ea, "first at #%ld value 0x%llx", a, g_trace[a].Value);
  if (b >= 0) snprintf(eb, sizeof eb, "first at #%ld value 0x%llx", b, g_trace[b].Value);
  kshim_fail("MMIO", "order: write PA 0x%llx (mask 0x%llx, %s) must precede write PA 0x%llx (mask 0x%llx, %s); %lu events traced",
    PaA, MaskA, ea, PaB, MaskB, eb, g_ntrace);
}

// ---- MmMapIoSpaceEx / MmUnmapIoSpace ----
PVOID MmMapIoSpaceEx(PHYSICAL_ADDRESS PhysicalAddress, SIZE_T NumberOfBytes, ULONG Protect)
{
  UNREFERENCED_PARAMETER(Protect);
  kshim_require_irql("MmMapIoSpaceEx", DISPATCH_LEVEL);
  ULONG64 pa = (ULONG64)PhysicalAddress.QuadPart;
  kshim_big_lock();
  KSHIM_WINDOW *w = WindowOfPa(pa, NumberOfBytes);
  if (!w) {
    kshim_big_unlock();
    printf("kshim: MmMapIoSpaceEx(PA 0x%llx, 0x%Ix bytes) -> NULL: no MMIO window covers this range\n", pa, NumberOfBytes);
    return NULL;
  }
  if (g_nmap == KSHIM_MAX_MAPPINGS) kshim_fail("MMIO", "mapping: more than %d MmMapIoSpaceEx mappings", KSHIM_MAX_MAPPINGS);
  PVOID va = (PVOID)(w->Va + (pa - w->Pa));
  g_map[g_nmap].Va = va;
  g_map[g_nmap].Size = NumberOfBytes;
  g_map[g_nmap].Pa = pa;
  g_nmap++;
  g_nmap_total++;
  kshim_big_unlock();
  return va;
}

ULONG kshim_mmio_map_count(VOID)
{
  ULONG V;

  kshim_big_lock();
  V = g_nmap_total;
  kshim_big_unlock();
  return V;
}

PVOID MmMapIoSpace(PHYSICAL_ADDRESS PhysicalAddress, SIZE_T NumberOfBytes, MEMORY_CACHING_TYPE CacheType)
{
  UNREFERENCED_PARAMETER(CacheType);
  return MmMapIoSpaceEx(PhysicalAddress, NumberOfBytes, PAGE_READWRITE | PAGE_NOCACHE);
}

VOID MmUnmapIoSpace(PVOID BaseAddress, SIZE_T NumberOfBytes)
{
  kshim_require_irql("MmUnmapIoSpace", DISPATCH_LEVEL);
  kshim_big_lock();
  for (ULONG i = 0; i < g_nmap; i++) {
    if (g_map[i].Va == BaseAddress && g_map[i].Size == NumberOfBytes) {
      g_map[i] = g_map[--g_nmap];
      kshim_big_unlock();
      return;
    }
  }
  kshim_fail("MMIO", "mapping: MmUnmapIoSpace(%p, 0x%Ix) matches no MmMapIoSpaceEx mapping (%lu outstanding)", BaseAddress, NumberOfBytes, g_nmap);
}

// ---- 用例 ----
static VOID DropWindows(VOID)
{
  for (ULONG i = 0; i < g_nwin; i++) _aligned_free((void *)g_win[i].Va);
  g_nwin = 0;
  g_nmap = 0;
  g_ntrace = 0;
  g_nmap_total = 0;
}

VOID kshim_mmio_reset(VOID)
{
  kshim_big_lock();
  DropWindows();
  kshim_big_unlock();
}

VOID kshim_mmio_case_end(VOID)
{
  kshim_big_lock();
  if (g_nmap) {
    kshim_fail("LEAK", "case end: %lu MmMapIoSpaceEx mapping(s) not unmapped, first PA 0x%llx 0x%Ix bytes at %p", g_nmap, g_map[0].Pa,
      g_map[0].Size, g_map[0].Va);
  }
  DropWindows();
  kshim_big_unlock();
}
