// test_kmd_mem.c：内存管理的状态机（alloc.c、paging.c、bstor.c、vopmmu.c，与驱动其余源文件整份链接）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：TST-HOST-KMD
#include "kmd_test.h"
#include "hwq.h"          // RkgHwqRunPagingTable：系统上下文暂存提交的执行端（第 9 节）
#include "../../driver/video.h"  // 驱动的 GPU_VIDEO：包含次序里 WDK 的 km\video.h 排在 driver\ 之前（run-kshim.ps1 的 $kshimInc），写 "video.h" 取到 WDK 的头
#include "heap.h"         // RKG_HEAP_POOL / RKG_HEAP 的布局：分块堆用例核对块表的次序
#include "dispout.h"      // RkgAllocQueryOpen 与 RKG_DISP_BLT_ALLOC（第 11 节：分配外壳）
#include "vopmmu.h"       // vop_mmu 外壳的状态与自释放断言（第 11 节）
#include "video_calc.h"   // VID-MMU-SHAD 的编解码与匹配（第 14 节）
#include "video_vsi_calc.h"   // AV1 VSI 的 PTA/DTE/PTE 编码（第 14 节）
#include "vidshadhold.h"  // RKG_VID_HELD_FMT_V2 / _VSI
#include "video_eng.h"    // RKG_VID_JOB：vid-shad-purge-before-release 在 vdec0 队首摆一个本进程正在执行的作业（第 14c 节）
#include "pg_hooks.h"     // RKG_PG_HOOKS：vm.c / paging.c 调上层的表（第 17 节）
#include "vmmu.h"         // RkgVidShadHook：分页钩子表 VidShadSync 一项的提供方（第 17 节）
#include "vmfault.h"      // RkgSchedHandleMmuFaults：页错误的处置入口（vm-as-suspend-resume 第 4 步）
#include <stdio.h>
#include <string.h>

// ---- 表页缓存（替代 gem.c） ----------------------------------------------------------------------------------------
// gem.c 的表页缓存按 16 页一块向系统要页、整块空闲时解除映射还给系统。这里每页单独分配与归还：归还即解除映射，
// 之后经旧地址访问由 ASan 报 use-after-poison。契约与 gem.c 相同（4 KiB、写合并映射、交出前清零、PA < 2^40），只是
// 解除映射来得更早，对"归还之后不得再访问"更严。另有一个钩子：每归还一页调用一次，测试借它在拆表的半途插入读者。
// gem.c 的内核 BO 函数被测路径不用，给报错桩。
#define TP_MAX 1024u
typedef struct { PMDL Mdl; PUCHAR Cpu; ULONG64 Pa; } TP_PAGE;
static TP_PAGE g_Tp[TP_MAX];
static ULONG g_TpLive;
static VOID (*g_TpOnFree)(ULONG64 Pa);

static NTSTATUS TpAlloc(PVOID *Cpu, PULONG64 Pa, ULONG64 High)
{
  PHYSICAL_ADDRESS lo, hi, skip;
  lo.QuadPart = 0;
  hi.QuadPart = (LONGLONG)High;
  skip.QuadPart = 0;
  *Cpu = NULL;
  *Pa = 0;
  for (ULONG i = 0; i < TP_MAX; i++) {
    if (g_Tp[i].Mdl) continue;
    PMDL m = MmAllocatePagesForMdlEx(lo, hi, skip, PAGE_SIZE, MmWriteCombined, MM_ALLOCATE_FULLY_REQUIRED);
    if (!m) return STATUS_INSUFFICIENT_RESOURCES;
    PUCHAR va = (PUCHAR)MmMapLockedPagesSpecifyCache(m, KernelMode, MmWriteCombined, NULL, FALSE, NormalPagePriority | MdlMappingNoExecute);
    if (!va) { MmFreePagesFromMdl(m); ExFreePool(m); return STATUS_INSUFFICIENT_RESOURCES; }
    RtlZeroMemory(va, PAGE_SIZE);
    g_Tp[i].Mdl = m;
    g_Tp[i].Cpu = va;
    g_Tp[i].Pa = (ULONG64)MmGetMdlPfnArray(m)[0] << PAGE_SHIFT;
    g_TpLive++;
    *Cpu = va;
    *Pa = g_Tp[i].Pa;
    return STATUS_SUCCESS;
  }
  return STATUS_INSUFFICIENT_RESOURCES;
}

NTSTATUS RkgTablePageAlloc(PRKG_ENGINE Eng, PVOID *Cpu, PULONG64 Pa) { UNREFERENCED_PARAMETER(Eng); return TpAlloc(Cpu, Pa, (1ull << 40) - 1); }
NTSTATUS RkgTablePageAllocBelow4G(struct _RKG_ENGINE *Eng, PVOID *Cpu, ULONG64 *Pa) { UNREFERENCED_PARAMETER(Eng); return TpAlloc(Cpu, Pa, (1ull << 32) - 1); }

VOID RkgTablePageFree(PRKG_ENGINE Eng, PVOID Cpu, ULONG64 Pa)
{
  UNREFERENCED_PARAMETER(Eng);
  for (ULONG i = 0; i < TP_MAX; i++) {
    if (g_Tp[i].Mdl == NULL || g_Tp[i].Cpu != (PUCHAR)Cpu) continue;
    if (g_Tp[i].Pa != Pa) kshim_fail("STUB", "RkgTablePageFree(cpu %p, pa 0x%llx): the page was handed out with pa 0x%llx", Cpu, Pa, g_Tp[i].Pa);
    MmUnmapLockedPages(g_Tp[i].Cpu, g_Tp[i].Mdl);
    MmFreePagesFromMdl(g_Tp[i].Mdl);
    ExFreePool(g_Tp[i].Mdl);
    RtlZeroMemory(&g_Tp[i], sizeof g_Tp[i]);
    g_TpLive--;
    if (g_TpOnFree) g_TpOnFree(Pa);
    return;
  }
  kshim_fail("STUB", "RkgTablePageFree(cpu %p, pa 0x%llx): not a page from the table page cache", Cpu, Pa);
}

// 设备删除时 gem.c 收表页缓存与 MCU 窗口分配器；这里的页随归还即释放，没有缓存要收。MCU 窗口分配器只在固件装载时建。
VOID RkgGemEngineCleanup(PRKG_ENGINE Eng)
{
  if (g_TpLive) kshim_fail("LEAK", "RkgGemEngineCleanup: %lu table page(s) still in use at device removal", g_TpLive);
  if (Eng->McuWinAlloc != NULL) kshim_fail("STUB", "RkgGemEngineCleanup: MCU window allocator %p present; the firmware is never loaded here", Eng->McuWinAlloc);
}

// 内核 BO 的引用计数：只有 RkgVmMapKernel/RkgVmUnmapKernel 的用例构造自己的 RKG_BO（CreateFlags = KBO_TEST_MARK），
// 别的路径（RkgKboCreate 返回的 RKG_KBO 没有 Bo）仍按"不该走到"报违例。
#define KBO_TEST_MARK 'TBOK'
VOID RkgBoGet(RKG_BO *Bo)
{
  if (Bo != NULL && Bo->CreateFlags == KBO_TEST_MARK) {
    InterlockedIncrement(&Bo->Ref);
    return;
  }
  kshim_fail("STUB", "RkgBoGet: kernel BOs are not used on these paths");
}
VOID RkgBoPut(RKG_BO *Bo)
{
  if (Bo != NULL && Bo->CreateFlags == KBO_TEST_MARK) {
    InterlockedDecrement(&Bo->Ref);
    return;
  }
  kshim_fail("STUB", "RkgBoPut: kernel BOs are not used on these paths");
}
// 内核 BO：缺省报错。分块堆用例（第 8 节）打开 g_Kbo.On，按开发板实测的地址依次交出：GPU 地址取 Va[]，CPU 一侧是
// 每个 BO 的前 8 KiB（heap context 128 × 64 B 正好 8 KiB；chunk 在 KboInit = 1 时只写块头 64 B），交出前填满 0xA5，
// 用来核对驱动显式写零的范围。不建 RKG_BO（Bo = NULL）：KboInit = 2 的哨兵填充要用 Bo->Mdl，用例不开它。
// Whole 置真时（超过 16 块的堆与读块尾的用例）每个 BO 的 CPU 一侧按 BO 的大小另行分配、覆盖整块，同样填满 0xA5，销毁时
// 释放；块最小 128 KiB（jobseq.h 的 JS_HEAP_CHUNK_MIN），前 8 KiB 的 Mem[] 盖不住块尾。
#define KBO_STUB_MAX   24u
#define KBO_STUB_BYTES 8192u
typedef struct {
  BOOLEAN  On;
  BOOLEAN  Whole;                        // CPU 一侧覆盖整个 BO（Big[]）
  ULONG    Count;                        // Va[] 里可交出的个数
  ULONG    Next;                         // 下一个交出的下标
  ULONG    Live;                         // 交出后还没有销毁的个数
  ULONG64  Va[KBO_STUB_MAX];
  ULONG    Flags[KBO_STUB_MAX];          // 驱动建 BO 时给的属性
  BOOLEAN  Freed[KBO_STUB_MAX];
  RKG_KBO  Kbo[KBO_STUB_MAX];
  ULONG64  Mem[KBO_STUB_MAX][KBO_STUB_BYTES / sizeof(ULONG64)];
  UCHAR   *Big[KBO_STUB_MAX];             // Whole 时的 CPU 一侧（malloc，销毁时释放）
} KBO_STUB;
static KBO_STUB g_Kbo;

NTSTATUS RkgKboCreate(PRKG_ENGINE Eng, RKG_VM *Vm, ULONG Size, ULONG Flags, RKG_KBO **Out)
{
  ULONG n;

  UNREFERENCED_PARAMETER(Eng);
  *Out = NULL;
  if (!g_Kbo.On) kshim_fail("STUB", "RkgKboCreate: kernel BOs are not used on these paths");
  if (g_Kbo.Next >= g_Kbo.Count) return STATUS_INSUFFICIENT_RESOURCES;
  n = g_Kbo.Next++;
  memset(g_Kbo.Mem[n], 0xA5, sizeof(g_Kbo.Mem[n]));
  g_Kbo.Kbo[n].Bo = NULL;
  g_Kbo.Kbo[n].Vm = Vm;
  g_Kbo.Kbo[n].GpuVa = g_Kbo.Va[n];
  g_Kbo.Kbo[n].Cpu = (volatile UCHAR *)g_Kbo.Mem[n];
  if (g_Kbo.Whole) {
    g_Kbo.Big[n] = (UCHAR *)malloc(Size);
    if (g_Kbo.Big[n] == NULL) kshim_fail("STUB", "RkgKboCreate: no host memory for a %lu-byte kernel BO", Size);
    memset(g_Kbo.Big[n], 0xA5, Size);
    g_Kbo.Kbo[n].Cpu = (volatile UCHAR *)g_Kbo.Big[n];
  }
  g_Kbo.Kbo[n].Size = Size;
  g_Kbo.Kbo[n].Flags = Flags;
  g_Kbo.Flags[n] = Flags;
  g_Kbo.Freed[n] = FALSE;
  g_Kbo.Live++;
  *Out = &g_Kbo.Kbo[n];
  return STATUS_SUCCESS;
}

VOID RkgKboDestroy(RKG_KBO *Kbo)
{
  if (!g_Kbo.On) kshim_fail("STUB", "RkgKboDestroy: kernel BOs are not used on these paths");
  if (Kbo == NULL) return;
  for (ULONG n = 0; n < g_Kbo.Next; n++) {
    if (Kbo == &g_Kbo.Kbo[n]) {
      if (g_Kbo.Freed[n]) kshim_fail("STUB", "RkgKboDestroy: kernel BO at %llx destroyed twice", Kbo->GpuVa);
      g_Kbo.Freed[n] = TRUE;
      g_Kbo.Live--;
      free(g_Kbo.Big[n]);
      g_Kbo.Big[n] = NULL;
      return;
    }
  }
  kshim_fail("STUB", "RkgKboDestroy: %p is not a kernel BO handed out by the stub", (PVOID)Kbo);
}

// 交出的第 n 个 BO 的块头 next（CPU 一侧的第 0 个 64 位字）
static ULONG64 KboNext(ULONG n) { return g_Kbo.Mem[n][0]; }

// ---- 共用：VidMm 一侧的页表页、进程与分页操作 ------------------------------------------------------------------------
// VidMm 给的页表页：一页清零的写合并内存，CPU 地址交给 UPDATE_PAGE_TABLE（CPU_VIRTUAL 模式）。
typedef struct { PMDL Mdl; volatile ULONG64 *Va; } VM_PT;

static VOID PtAlloc(VM_PT *T)
{
  PHYSICAL_ADDRESS lo, hi, skip;
  lo.QuadPart = 0;
  hi.QuadPart = (LONGLONG)((1ull << 40) - 1);
  skip.QuadPart = 0;
  T->Mdl = MmAllocatePagesForMdlEx(lo, hi, skip, PAGE_SIZE, MmWriteCombined, MM_ALLOCATE_FULLY_REQUIRED);
  T->Va = T->Mdl ? (volatile ULONG64 *)MmMapLockedPagesSpecifyCache(T->Mdl, KernelMode, MmWriteCombined, NULL, FALSE, NormalPagePriority) : NULL;
  if (!T->Va) kshim_fail("STUB", "test: cannot allocate a VidMm page table page");
}

static VOID PtFree(VM_PT *T)
{
  MmUnmapLockedPages((PVOID)T->Va, T->Mdl);
  MmFreePagesFromMdl(T->Mdl);
  ExFreePool(T->Mdl);
  T->Mdl = NULL;
  T->Va = NULL;
}

// 预留区：VidMm 按驱动的请求（256 MiB、2 MiB 对齐、BaseAddress 0）选起点。开发板实测起点 0x200000
// （docs/kmd/memory/page-tables/design.md 的"预留区 [0x200000, 0x10200000)"）。
#define BOARD_RESV_START 0x200000ull
static ULONG64 g_ResvStart = BOARD_RESV_START;

static NTSTATUS APIENTRY FakeReserveGpuVa(IN_CONST_HANDLE hAdapter, INOUT_PDXGKARGCB_RESERVEGPUVIRTUALADDRESSRANGE Args)
{
  UNREFERENCED_PARAMETER(hAdapter);
  if (Args->SizeInBytes != RKG_RESV_SIZE || Args->AllowUserModeMapping != 0) return STATUS_INVALID_PARAMETER;
  Args->StartVirtualAddress = g_ResvStart;
  return STATUS_SUCCESS;
}

// 用户进程：系统进程不预留（CreateProcess 只给用户进程建 KMD 叶表与 KMD level-1 表）。
static PRKG_PROCESS ProcCreate(PGPU_DEVICE Dev, HANDLE DxgkProcess)
{
  DXGKARG_CREATEPROCESS a;
  RtlZeroMemory(&a, sizeof a);
  a.hDxgkProcess = DxgkProcess;
  NTSTATUS st = RkgDxgkCreateProcess(Dev, &a);
  KCHECK(NT_SUCCESS(st) && a.hKmdProcess != NULL, "CreateProcess(dxgk %p): status 0x%08lx, hKmdProcess %p", DxgkProcess, st, a.hKmdProcess);
  return (PRKG_PROCESS)a.hKmdProcess;
}

// 立即路径（pDmaBuffer 为 NULL）的 UPDATE_PAGE_TABLE：一张表的 Num 项都写成同一个 PTE（Flags.Repeat）。
static NTSTATUS PgUpdateRepeat(PGPU_DEVICE Dev, PRKG_PROCESS P, VM_PT *T, UINT Level, ULONG64 FirstVa, UINT Start, UINT Num, const DXGK_PTE *Pte)
{
  DXGKARG_BUILDPAGINGBUFFER a;
  RtlZeroMemory(&a, sizeof a);
  a.Operation = DXGK_OPERATION_UPDATE_PAGE_TABLE;
  a.UpdatePageTable.PageTableLevel = Level;
  a.UpdatePageTable.PageTableAddress.CpuVirtual = (PVOID)T->Va;
  a.UpdatePageTable.hProcess = (HANDLE)P;
  a.UpdatePageTable.UpdateMode = DXGK_PAGETABLEUPDATE_CPU_VIRTUAL;
  a.UpdatePageTable.pPageTableEntries = (DXGK_PTE *)Pte;
  a.UpdatePageTable.StartIndex = Start;
  a.UpdatePageTable.NumPageTableEntries = Num;
  a.UpdatePageTable.Flags.Repeat = 1;
  a.UpdatePageTable.FirstPteVirtualAddress = FirstVa;
  return RkgDxgkBuildPagingBuffer(Dev, &a);
}

static PGPU_DEVICE MemDevAdd(VOID)
{
  PGPU_DEVICE Dev = KmdDevAdd();
  // StartDevice 存回调表（① 回调表与句柄）；这里只放 CreateProcess 用到的预留回调与句柄
  Dev->Iface.DeviceHandle = (HANDLE)Dev;
  Dev->Iface.DxgkCbReserveGpuVirtualAddressRange = FakeReserveGpuVa;
  return Dev;
}

// ---- 1. 预留区的 level-2 接回只认覆盖预留区的那张表 -----------------------------------------------------------------
// 每 512 GiB 各有一张 level-2 表，预留区所在项在每一张里的下标都是 0。缺陷：只按下标判，别的 512 GiB 的 level-2 表把
// 第 0 项写成无效时也被当成预留区的上级项，改写成指向 KMD level-1 表的描述符，内核专用的预留区就挂到了用户可达的
// 高地址上（例如 512 GiB + 2 MiB 处能访问到 CSF 环与同步对象）。
// 先在第一个 512 GiB 的 level-2 表上走一遍正常的接回（证明测试确实走到了判定），再写 512 GiB 处的 level-2 表。
static VOID TestResvLinkOtherL2(VOID)
{
  KmdCaseBegin("resv-link-other-l2");
  PGPU_DEVICE Dev = MemDevAdd();
  PRKG_PROCESS P = ProcCreate(Dev, (HANDLE)(ULONG_PTR)0x5000);
  KCHECK(P && P->ResvStart == BOARD_RESV_START && P->ResvSize == RKG_RESV_SIZE && P->LeafCount == RKG_RESV_LEAVES && P->KmdL1Pa != 0,
    "process %p: reservation [0x%llx, +0x%llx), %lu KMD leaf tables, KMD level-1 pa 0x%llx (board reservation start 0x200000)",
    P, P ? P->ResvStart : 0, P ? P->ResvSize : 0, P ? P->LeafCount : 0, P ? P->KmdL1Pa : 0);
  ULONG64 kmdL1 = MCUPT_DESC_TABLE | (P->KmdL1Pa & MCUPT_PA_MASK);
  DXGK_PTE inval;
  RtlZeroMemory(&inval, sizeof inval);   // Valid = 0：VidMm 建表时整张写成无效

  VM_PT t0, t1;
  PtAlloc(&t0);
  PtAlloc(&t1);
  ULONG mark = KmdLogMark();
  NTSTATUS st = PgUpdateRepeat(Dev, P, &t0, 2, 0, 0, 512, &inval);
  KCHECK(st == STATUS_SUCCESS && t0.Va[0] == kmdL1 && t0.Va[1] == 0 && RkgProcessResvLinked((HANDLE)P),
    "level-2 table at va 0 (covers the reservation), 512 entries invalid: entry 0 = 0x%llx (want the KMD level-1 descriptor 0x%llx), "
    "entry 1 = 0x%llx, reservation linked %u", t0.Va[0], kmdL1, t0.Va[1], RkgProcessResvLinked((HANDLE)P));
  KCHECK(KmdLogFind(mark, "pg resv relink l2 #") != NULL, "level-2 relink of the covering table logs 'pg resv relink l2'");

  mark = KmdLogMark();
  st = PgUpdateRepeat(Dev, P, &t1, 2, 0x8000000000ull, 0, 512, &inval);
  KCHECK(st == STATUS_SUCCESS && t1.Va[0] == t1.Va[1] && t1.Va[0] != kmdL1,
    "level-2 table at va 0x8000000000 (512 GiB, another table), entry 0 invalid: entry 0 = 0x%llx, entry 1 = 0x%llx; "
    "entry 0 must be written as given, not as the KMD level-1 descriptor 0x%llx", t1.Va[0], t1.Va[1], kmdL1);
  KCHECK(KmdLogFind(mark, "pg resv relink l2 #") == NULL && KmdLogFind(mark, "is not the table that covers the reservation") != NULL,
    "512 GiB level-2 table: no relink line; the 'is not the table that covers the reservation' line is written");
  KCHECK(t0.Va[0] == kmdL1 && RkgProcessResvLinked((HANDLE)P),
    "the covering table keeps entry 0 = 0x%llx and the reservation stays linked (%u)", t0.Va[0], RkgProcessResvLinked((HANDLE)P));

  RkgDxgkDestroyProcess(Dev, (HANDLE)P);
  PtFree(&t0);
  PtFree(&t1);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// ---- 2. vop_mmu 拆表时不拿锁的读者 ---------------------------------------------------------------------------------
// 翻页的首末页核对（RkgVopMmuScanCheck，可在 DIRQL）与渲染页表项的换算（RkgVopMmuAperturePte）不拿互斥体，只看"已建好"
// 与页表页指针。缺陷：拆表先逐张还页表页（还页即解除映射）、最后才清"已建好"与指针，还页期间读者按已解除映射的指针
// 读表项（内核里即缺页蓝屏）。测试在每还一页之后插入两个读者（核对在 DIRQL），要求它们都看到"没有表"。
// 另断言没有人进入读者计数时拆表立即完成：不进入等读者的 1 ms 轮询（以虚拟时钟没有前进判断）。
// 输入取开发板实测：固件帧缓冲 0xE76E0000（docs/display/scanout/flip/testing.md 的 "flip per port" 组）、1080p 一整面 0x7E9000
// （docs/d3d-umd/present/primary-mode/platform.md）；CLUSTER1 扫描光圈地址 0x41030000、UNMAP 撤下 2072 页
// （docs/kmd/memory/scanout-segment/design.md 与 testing.md）。
#define BOARD_FW_SCAN_PA   0xE76E0000ull
#define BOARD_FW_SCAN_LEN  0x7E9000ull
#define BOARD_AP_IOVA      0x41030000ull
#define BOARD_AP_PAGES     2072u

typedef struct {
  ULONG Frees;        // 拆表还了几页
  ULONG Bad;          // 读者没有看到"没有表"的次数
  uint32_t ApSt, ScanSt;
} TEARDOWN_PROBE;
static TEARDOWN_PROBE g_Probe;

static VOID ScanAtDirql(PVOID Ctx)
{
  *(uint32_t *)Ctx = RkgVopMmuScanCheck(BOARD_AP_IOVA, (uint64_t)BOARD_AP_PAGES * PAGE_SIZE);
}

static VOID ProbeReadersOnFree(ULONG64 Pa)
{
  RKG_VOPMMU_APTE ap;
  uint32_t scan = 0;
  g_Probe.Frees++;
  // 段 1 的页地址：光圈内偏移 0x1030000 的那一页
  uint32_t st = RkgVopMmuAperturePte((BOARD_AP_IOVA - 0x40000000ull) >> PAGE_SHIFT, &ap);
  kshim_run_at_irql(KSHIM_DIRQL, ScanAtDirql, &scan);
  if ((st != RKG_VOPMMU_APTE_NOTREADY || scan != RKG_VOPMMU_SCAN_NOTREADY) && g_Probe.Bad++ == 0) {
    g_Probe.ApSt = st;
    g_Probe.ScanSt = scan;
    KCHECK(FALSE, "vop_mmu teardown, after returning table page #%lu (pa 0x%llx): RkgVopMmuAperturePte = %u (iova 0x%llx, entry 0x%x), "
      "RkgVopMmuScanCheck at DIRQL = %u; both must say 'no table' (%u, %u) while pages are being returned",
      g_Probe.Frees, Pa, st, ap.Iova, ap.Ent, scan, RKG_VOPMMU_APTE_NOTREADY, RKG_VOPMMU_SCAN_NOTREADY);
  }
}

static VOID TestVopMmuTeardownReaders(VOID)
{
  KmdCaseBegin("vopmmu-teardown-readers");
  PGPU_DEVICE Dev = MemDevAdd();
  PRKG_ENGINE Eng = RkgEng(Dev);
  uint32_t b = RkgVopMmuTableBuild(Eng, BOARD_FW_SCAN_PA, BOARD_FW_SCAN_LEN);
  RKG_VOPMMU_PLAN plan;
  RtlZeroMemory(&plan, sizeof plan);
  KCHECK(b == RKG_VOPMMU_BUILD_OK && RkgVopMmuTablePlan(&plan) && plan.ApertureBase == 0x40000000ull,
    "vop_mmu table built for firmware window 0x%llx + 0x%llx: result %u, aperture base 0x%llx, %lu table pages live",
    BOARD_FW_SCAN_PA, BOARD_FW_SCAN_LEN, b, plan.ApertureBase, g_TpLive);
  ULONG livePages = g_TpLive;

  // VidMm 把一块分配映射进光圈（MAP_APERTURE_SEGMENT，立即路径）：开发板 CLUSTER1 扫的那一段
  PHYSICAL_ADDRESS lo, hi, skip;
  lo.QuadPart = 0;
  hi.QuadPart = (LONGLONG)((1ull << 32) - 1);
  skip.QuadPart = 0;
  PMDL mdl = MmAllocatePagesForMdlEx(lo, hi, skip, (SIZE_T)BOARD_AP_PAGES * PAGE_SIZE, MmWriteCombined, MM_ALLOCATE_FULLY_REQUIRED);
  DXGKARG_BUILDPAGINGBUFFER a;
  RtlZeroMemory(&a, sizeof a);
  a.Operation = DXGK_OPERATION_MAP_APERTURE_SEGMENT;
  a.MapApertureSegment.SegmentId = RKG_VOPMMU_SEG_APERTURE;
  a.MapApertureSegment.OffsetInPages = (SIZE_T)((BOARD_AP_IOVA - 0x40000000ull) >> PAGE_SHIFT);
  a.MapApertureSegment.NumberOfPages = BOARD_AP_PAGES;
  a.MapApertureSegment.pMdl = mdl;
  ULONG mark = KmdLogMark();
  (VOID)RkgDxgkBuildPagingBuffer(Dev, &a);
  RKG_VOPMMU_APTE ap;
  uint32_t st = RkgVopMmuAperturePte((BOARD_AP_IOVA - 0x40000000ull) >> PAGE_SHIFT, &ap);
  uint32_t scan = RkgVopMmuScanCheck(BOARD_AP_IOVA, (uint64_t)BOARD_AP_PAGES * PAGE_SIZE);
  ULONG64 pa0 = (ULONG64)MmGetMdlPfnArray(mdl)[0] << PAGE_SHIFT;
  KCHECK(KmdLogFind(mark, "pg map_aperture #") && st == RKG_VOPMMU_APTE_OK && ap.Pa == pa0 && scan == RKG_VOPMMU_SCAN_OK,
    "before teardown: MAP_APERTURE_SEGMENT off 0x1030 x %u pages -> RkgVopMmuAperturePte = %u pa 0x%llx (mdl page 0 pa 0x%llx), "
    "RkgVopMmuScanCheck(0x41030000) = %u", BOARD_AP_PAGES, st, ap.Pa, pa0, scan);

  RtlZeroMemory(&g_Probe, sizeof g_Probe);
  g_TpOnFree = ProbeReadersOnFree;
  ULONG64 tBefore = kshim_clock_now();
  RkgVopMmuTableTearDown(Eng);
  ULONG64 tAfter = kshim_clock_now();
  g_TpOnFree = NULL;
  KCHECK(g_Probe.Frees == livePages && g_Probe.Bad == 0 && g_TpLive == 0,
    "vop_mmu teardown returned %lu of %lu table pages; readers probed after each return saw 'no table' every time (%lu bad, "
    "first AperturePte %u, ScanCheck %u)", g_Probe.Frees, livePages, g_Probe.Bad, g_Probe.ApSt, g_Probe.ScanSt);

  // 没有读者进入时拆表不等待：虚拟时钟只在驱动睡眠（KeDelayExecutionThread 的 1 ms 轮询）与忙等时前进，拆表前后两次
  // 读数相同，说明它一次也没有进入轮询。这条断言守的是"读者计数为 0 就不等"：把等待写成恒等 1000 ms（不看计数、轮询满
  // 1000 次）时这里前进 1000 ms，写成"至少等一轮"时前进 1 ms，两种都让本条失败。
  KCHECK(tAfter == tBefore,
    "vop_mmu teardown with no reader inside: the virtual clock moved on by %llu us (want 0; a teardown that waits "
    "regardless of the reader count spends 1000 ms here), %lu of %lu table page(s) returned",
    (tAfter - tBefore) / 10ull, g_Probe.Frees, livePages);

  MmFreePagesFromMdl(mdl);
  ExFreePool(mdl);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// ---- 3. 拆表等不拿锁的读者 -------------------------------------------------------------------------------------------
// 拆表清"已建好"之后要等正在读页表页的读者离开才还页。缺陷：读者一侧没有同步，拆表可以在读者已经取到页表页指针、
// 还没读表项时把页还掉（内核里即缺页蓝屏）。测试在主线程里模拟一个已经取得表、还没读完的读者：拆表在工作线程上跑，
// 要求它停在这一位上——一页也不还，新来的读者（翻页核对在 DIRQL、渲染页表项的换算在 PASSIVE）都看到"没有表"；
// 读者离开之后拆表把全部表页还掉，不写留页的 'E' 行。
// 观测点用虚拟时钟：拆表在等读者时才让出 CPU 并推进时钟（1 ms 一次轮询），时钟不走说明它没进等待，时钟走了而还页数
// 为 0 说明它停在等待里。输入沿用上一节的开发板实测常量。
typedef struct {
  PRKG_ENGINE Eng;
  KEVENT      Returned;      // 拆表返回
} TEARDOWN_CALL;

static volatile LONG g_FreeCount;   // 拆表还了几页（工作线程里改）

static VOID CountOnFree(ULONG64 Pa)
{
  UNREFERENCED_PARAMETER(Pa);
  (VOID)InterlockedIncrement(&g_FreeCount);
}

// 拆表线程停在第几次轮询上等主线程：主线程在这一次之后采样、让读者离开，再放行。10 次即虚拟时钟前进 10 ms，
// 远在拆表的上限（1000 次轮询）之内。先后由下面的钩子确定，不靠真实调度：电脑负载高、主线程迟迟得不到 CPU 时，
// 拆表线程也只能停在这一次轮询里，不会先把 1000 次跑满。
#define TEARDOWN_HOLD_POLL 10
static volatile LONG g_HoldPolls;           // 拆表线程进入等读者的循环之后的轮询次数（钩子里数）
static volatile LONG g_HoldRelease;         // 主线程采样完毕、读者已离开：钩子放行
static __declspec(thread) BOOLEAN t_IsTeardownThread;  // 钩子只拦拆表线程，主线程的延时（若有）不计数、不阻塞

static VOID HoldTeardownPoll(VOID)
{
  if (!t_IsTeardownThread) return;
  if (InterlockedIncrement(&g_HoldPolls) != TEARDOWN_HOLD_POLL) return;
  while (InterlockedCompareExchange(&g_HoldRelease, 0, 0) == 0) kshim_os_yield();
}

static VOID TeardownThread(PVOID P)
{
  TEARDOWN_CALL *c = (TEARDOWN_CALL *)P;
  t_IsTeardownThread = TRUE;
  RkgVopMmuTableTearDown(c->Eng);
  t_IsTeardownThread = FALSE;
  KeSetEvent(&c->Returned, 0, FALSE);
}

static VOID TestVopMmuTeardownWaitsReader(VOID)
{
  KmdCaseBegin("vopmmu-teardown-waits-reader");
  PGPU_DEVICE Dev = MemDevAdd();
  PRKG_ENGINE Eng = RkgEng(Dev);
  RKG_VOPMMU_PLAN plan;
  RtlZeroMemory(&plan, sizeof plan);
  uint32_t b = RkgVopMmuTableBuild(Eng, BOARD_FW_SCAN_PA, BOARD_FW_SCAN_LEN);
  KCHECK(b == RKG_VOPMMU_BUILD_OK && RkgVopMmuTablePlan(&plan) && plan.ApertureBase == 0x40000000ull,
    "vop_mmu table built for firmware window 0x%llx + 0x%llx: result %u, aperture base 0x%llx, %lu table pages live",
    BOARD_FW_SCAN_PA, BOARD_FW_SCAN_LEN, b, plan.ApertureBase, g_TpLive);
  ULONG livePages = g_TpLive;

  // 1. 主线程模拟一个已经取得表、还没读完的读者
  uint32_t entered = RkgVopMmuReadEnter();
  KCHECK(entered == 1u, "RkgVopMmuReadEnter with the table built: %u (want 1, the caller may read the page table)",
    entered);
  uint32_t apNull = RkgVopMmuAperturePte(0x103u, NULL);
  KCHECK(apNull == RKG_VOPMMU_APTE_NOTREADY, "RkgVopMmuAperturePte with a NULL output: %u (want %u)", apNull,
    RKG_VOPMMU_APTE_NOTREADY);

  // 2. 只数还页次数的钩子；工作线程拆表
  TEARDOWN_CALL c;
  RtlZeroMemory(&c, sizeof c);
  c.Eng = Eng;
  KeInitializeEvent(&c.Returned, NotificationEvent, FALSE);
  g_FreeCount = 0;
  g_TpOnFree = CountOnFree;
  g_HoldPolls = 0;
  g_HoldRelease = 0;
  kshim_delay_hook = HoldTeardownPoll;
  ULONG mark = KmdLogMark();
  ULONG64 t0 = kshim_clock_now();
  PVOID th = kshim_thread_start(TeardownThread, &c);

  // 3. 等拆表线程在等读者的循环里停到第 TEARDOWN_HOLD_POLL 次轮询（只有在那里它才调延时、推进虚拟时钟），随后采样并
  //    让读者离开，再放行钩子。拆表不进等待（缺陷）时钩子不会到第 10 次：30 秒真实时间之后照常采样，下面的断言报出。
  ULONG64 deadline = kshim_os_ms() + 30000;
  while (InterlockedCompareExchange(&g_HoldPolls, 0, 0) < TEARDOWN_HOLD_POLL && kshim_os_ms() < deadline) kshim_os_yield();
  ULONG64 waited = kshim_clock_now() - t0;
  LONG    freesSoFar = InterlockedCompareExchange(&g_FreeCount, 0, 0);
  ULONG   liveSoFar = g_TpLive;
  RKG_VOPMMU_APTE ap;
  uint32_t scan = 0;
  kshim_run_at_irql(KSHIM_DIRQL, ScanAtDirql, &scan);
  uint32_t st = RkgVopMmuAperturePte((BOARD_AP_IOVA - 0x40000000ull) >> PAGE_SHIFT, &ap);
  LARGE_INTEGER t;
  t.QuadPart = 0;                     // 零超时：只看事件状态，不让出 CPU
  NTSTATUS early = KeWaitForSingleObject(&c.Returned, Executive, KernelMode, FALSE, &t);
  RkgVopMmuReadLeave();
  InterlockedExchange(&g_HoldRelease, 1);
  kshim_thread_join(th);
  kshim_delay_hook = NULL;
  g_TpOnFree = NULL;
  LONG freed = InterlockedCompareExchange(&g_FreeCount, 0, 0);

  // 4. 拆表停在等读者这一位上：时钟被推着走（它在轮询），一页也没还，新来的读者都进不来
  // 时钟以 100 ns 为单位：10000 即 1 ms，一次轮询。
  KCHECK(waited >= 10000ull,
    "teardown on another thread while one reader is inside: the virtual clock moved on by %llu us in %llu poll(s) "
    "(want at least 1000 us: it waits for the reader, 1 ms per poll)", waited / 10ull, waited / 10000ull);
  KCHECK(freesSoFar == 0 && liveSoFar == livePages && early == STATUS_TIMEOUT,
    "teardown inside the wait: %s, %ld of %lu table page(s) returned (want 0), %lu still live (want %lu)",
    early == STATUS_TIMEOUT ? "it did not return" : "it returned", freesSoFar, livePages, liveSoFar, livePages);
  KCHECK(scan == RKG_VOPMMU_SCAN_NOTREADY && st == RKG_VOPMMU_APTE_NOTREADY && ap.Ent == 0u && ap.Iova == 0ull,
    "while the teardown waits for the reader, a new reader is refused: RkgVopMmuScanCheck at DIRQL = %u (want %u), "
    "RkgVopMmuAperturePte = %u (want %u), entry 0x%x, iova 0x%llx", scan, RKG_VOPMMU_SCAN_NOTREADY, st,
    RKG_VOPMMU_APTE_NOTREADY, ap.Ent, ap.Iova);

  // 5. 读者离开：拆表还掉全部表页并返回，不走留页的那一支
  KCHECK(freed == (LONG)livePages && g_TpLive == 0,
    "after the reader left: teardown returned %ld of %lu table page(s), %lu still live (want 0)",
    freed, livePages, g_TpLive);
  KCHECK(KmdLogFind(mark, "lock-free reader(s) still inside") == NULL,
    "no 'lock-free reader(s) still inside' line: the reader left before the %u ms bound", 1000u);

  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// ---- 4. 共享后备存储：取用中的视图与销毁、换地址并发 ----------------------------------------------------------------
// 诊断 Escape 0x816 经 RkgBstorAcquire、RkgBstorViewRead、RkgBstorRelease 读写系统交来的后备存储视图；系统在
// DestroyAllocation 返回之后、在 SetAllocationBackingStore 换上新地址之后解除旧视图。缺陷：取用函数只取分配引用就放锁
// 返回，取用方在锁外读视图，销毁或换地址不等在途的访问，系统随即解除视图，访问中途读写无效的系统地址。
// 测试：取用方在工作线程里取到视图后不停地读（每次都是有界的拷贝，连起来模拟一次被调度拖长的访问），另一条工作线程
// 此时调销毁或换地址，DDI 返回后按系统的做法解除旧视图。要求：DDI 在取用方放手之前不返回，取用方的每一次读都读到原
// 内容；之后按 Label 再取用，销毁的找不到，换地址的拿到新地址。锁序由 kshim 的锁序图核对（AB-BA 即违例退出）。
// 输入取开发板实测：64 KiB 分配、私有标志 0x0080、Label 0x214CB5737B86、按资源句柄销毁
// （见 docs/kmd/memory/shared-backing-store/testing.md 的 kmtprobe bstor 判据与验证记录）。
#define BOARD_BSTOR_SIZE   0x10000ull
#define BOARD_BSTOR_LABEL  0x214CB5737B86ull
#define BSTOR_OFF          0x100u     // 取用方读的偏移（16 字节，同 0x816 的读长）
#define BSTOR_BLOCK_MS     300        // DDI 应当被挡住的观察时长：远大于 DDI 本身的耗时

// 系统空间视图的替身：按页取的内存与一份映射；解除映射之后经旧地址的 MmCopyMemory 回失败，直接访问由 ASan 报出。
typedef struct { PMDL Mdl; PUCHAR Va; } SYS_VIEW;

static VOID BsViewMake(SYS_VIEW *V, UCHAR Seed)
{
  PHYSICAL_ADDRESS lo, hi, skip;
  lo.QuadPart = 0;
  hi.QuadPart = (LONGLONG)((1ull << 40) - 1);
  skip.QuadPart = 0;
  V->Mdl = MmAllocatePagesForMdlEx(lo, hi, skip, (SIZE_T)BOARD_BSTOR_SIZE, MmCached, MM_ALLOCATE_FULLY_REQUIRED);
  V->Va = V->Mdl ? (PUCHAR)MmMapLockedPagesSpecifyCache(V->Mdl, KernelMode, MmCached, NULL, FALSE, NormalPagePriority) : NULL;
  if (!V->Va) kshim_fail("STUB", "test: cannot map a 64 KiB backing store view");
  for (ULONG i = 0; i < (ULONG)BOARD_BSTOR_SIZE; i++) V->Va[i] = (UCHAR)(i * 7u + Seed);
}

static VOID BsViewDrop(SYS_VIEW *V)
{
  if (!V->Mdl) return;
  MmUnmapLockedPages(V->Va, V->Mdl);
  MmFreePagesFromMdl(V->Mdl);
  ExFreePool(V->Mdl);
  V->Mdl = NULL;
  V->Va = NULL;
}

static VOID BsViewWant(UCHAR Seed, UCHAR Want[16])
{
  for (ULONG i = 0; i < 16; i++) Want[i] = (UCHAR)((BSTOR_OFF + i) * 7u + Seed);
}

typedef struct {
  PGPU_DEVICE Dev;
  UCHAR Want[16];
  NTSTATUS AcqSt;
  PVOID Addr;
  KEVENT InView;          // 取到视图、第一次读完
  volatile LONG Go;       // 主线程置 1：读完这一次就放手
  ULONG Reads, Bad;
  NTSTATUS BadSt;         // 第一次读坏时 RkgBstorViewRead 的回值
  SIZE_T BadDone;
} BSTOR_READER;

static BOOLEAN ReaderReadOnce(BSTOR_READER *R, const RKG_BSTOR_VIEW *V)
{
  UCHAR got[16];
  SIZE_T done = 0;
  NTSTATUS st = RkgBstorViewRead(V, BSTOR_OFF, got, sizeof got, &done);
  R->Reads++;
  if (NT_SUCCESS(st) && memcmp(got, R->Want, sizeof got) == 0) return TRUE;
  if (R->Bad++ == 0) {
    R->BadSt = st;
    R->BadDone = done;
  }
  return FALSE;
}

// 取用方（0x816 的写法）：取用 → 读 → 通知主线程 → 一直读到主线程放行 → 放手。期间不等待、不取别的锁。
static VOID BstorReader(PVOID Ctx)
{
  BSTOR_READER *R = (BSTOR_READER *)Ctx;
  RKG_BSTOR_VIEW v;
  R->AcqSt = RkgBstorAcquire(R->Dev, NULL, BOARD_BSTOR_LABEL, &v);
  if (!NT_SUCCESS(R->AcqSt)) {
    KeSetEvent(&R->InView, 0, FALSE);
    return;
  }
  R->Addr = v.Addr;
  (VOID)ReaderReadOnce(R, &v);
  KeSetEvent(&R->InView, 0, FALSE);
  while (InterlockedCompareExchange(&R->Go, 0, 0) == 0) (VOID)ReaderReadOnce(R, &v);
  (VOID)ReaderReadOnce(R, &v);
  RkgBstorRelease(&v);
}

typedef struct {
  PGPU_DEVICE Dev;
  HANDLE hAlloc;
  PVOID NewAddr;          // NULL：销毁分配；否则换成这个地址
  SYS_VIEW *Old;          // DDI 返回之后解除的旧视图
  NTSTATUS St;
  KEVENT Returned;
} BSTOR_WRITER;

static VOID BstorWriter(PVOID Ctx)
{
  BSTOR_WRITER *W = (BSTOR_WRITER *)Ctx;
  if (W->NewAddr == NULL) {
    DXGKARG_DESTROYALLOCATION d;
    RtlZeroMemory(&d, sizeof d);
    d.NumAllocations = 1;
    d.pAllocationList = &W->hAlloc;
    d.hResource = W->hAlloc;
    d.Flags.DestroyResource = 1;
    W->St = RkgDxgkDestroyAllocation(W->Dev, &d);
  } else {
    DXGKARG_SETALLOCATIONBACKINGSTORE s;
    s.hDriverAllocation = W->hAlloc;
    s.pBackingStore = W->NewAddr;
    W->St = RkgDxgkSetAllocationBackingStore(W->Dev, &s);
  }
  BsViewDrop(W->Old);   // 系统在 DDI 返回之后解除旧视图
  KeSetEvent(&W->Returned, 0, FALSE);
}

// 取用方持着视图时在另一条线程上调 DDI。回 TRUE = DDI 在观察时长内没有返回（被挡住）。
static BOOLEAN BstorRace(PGPU_DEVICE Dev, HANDLE hAlloc, SYS_VIEW *Old, UCHAR OldSeed, PVOID NewAddr, const char *What)
{
  BSTOR_READER r;
  BSTOR_WRITER w;
  RtlZeroMemory(&r, sizeof r);
  RtlZeroMemory(&w, sizeof w);
  r.Dev = Dev;
  BsViewWant(OldSeed, r.Want);
  KeInitializeEvent(&r.InView, NotificationEvent, FALSE);
  w.Dev = Dev;
  w.hAlloc = hAlloc;
  w.NewAddr = NewAddr;
  w.Old = Old;
  KeInitializeEvent(&w.Returned, NotificationEvent, FALSE);

  PVOID tr = kshim_thread_start(BstorReader, &r);
  LARGE_INTEGER t;
  t.QuadPart = -10LL * 1000 * 5000;   // 5 s
  NTSTATUS in = KeWaitForSingleObject(&r.InView, Executive, KernelMode, FALSE, &t);
  KCHECK(in == STATUS_SUCCESS && NT_SUCCESS(r.AcqSt) && r.Addr == Old->Va && r.Bad == 0,
    "%s: reader RkgBstorAcquire(label 0x%llx) = 0x%08lx, view %p (want %p), first read ok (%lu bad)",
    What, BOARD_BSTOR_LABEL, r.AcqSt, r.Addr, Old->Va, r.Bad);
  PVOID tw = kshim_thread_start(BstorWriter, &w);
  t.QuadPart = -10LL * 1000 * BSTOR_BLOCK_MS;
  NTSTATUS back = KeWaitForSingleObject(&w.Returned, Executive, KernelMode, FALSE, &t);
  KCHECK(back == STATUS_TIMEOUT,
    "%s while a reader holds the view: the DDI must wait for the reader to let go; it %s within %d ms (reader read %lu times so far)",
    What, back == STATUS_TIMEOUT ? "did not return" : "returned", BSTOR_BLOCK_MS, r.Reads);
  InterlockedExchange(&r.Go, 1);
  kshim_thread_join(tr);
  kshim_thread_join(tw);
  KCHECK(w.St == STATUS_SUCCESS && r.Reads >= 2 && r.Bad == 0,
    "%s: DDI status 0x%08lx; reader read the view %lu times, %lu bad (first bad: RkgBstorViewRead = 0x%08lx, %Iu/16 bytes); "
    "every read before release must see the original contents", What, w.St, r.Reads, r.Bad, r.BadSt, r.BadDone);
  return back == STATUS_TIMEOUT;
}

// 共享后备存储用例的适配器：StartDevice 的写法（链头、互斥量，特性由系统打开）。
static PGPU_DEVICE BstorDevAdd(VOID)
{
  PGPU_DEVICE Dev = KmdDevAdd();
  InitializeListHead(&Dev->Bstor.List);
  KeInitializeGuardedMutex(&Dev->Bstor.Lock);
  kshim_lock_name(&Dev->Bstor.Lock, "Dev->Bstor.Lock");
  Dev->Bstor.OsEnabled = 1;
  return Dev;
}

// 建一块开发板实测的共享分配并把 V 的视图交给系统，回分配句柄。Dev 的链头与互斥量须已就绪（BstorDevAdd）。V 由调用方
// 解除映射与还页（BsViewDrop）。
static HANDLE BstorAllocWithView(PGPU_DEVICE Dev, SYS_VIEW *V, UCHAR Seed)
{
  // 用户态 CreateAllocation2（资源、一个分配）：私有数据带 F_SHARE_KMD
  RKG_ALLOC_PRIV2 priv;
  RtlZeroMemory(&priv, sizeof priv);
  priv.Base.Magic = RKG_ALLOC_PRIV_MAGIC;
  priv.Base.Version = RKG_ALLOC_PRIV_VERSION_2;
  priv.Base.Flags = RKG_ALLOC_PRIV_F_SHARE_KMD;
  priv.Base.Label = BOARD_BSTOR_LABEL;
  priv.Size = BOARD_BSTOR_SIZE;
  DXGK_ALLOCATIONINFO ai;
  RtlZeroMemory(&ai, sizeof ai);
  ai.pPrivateDriverData = &priv;
  ai.PrivateDriverDataSize = sizeof priv;
  DXGKARG_CREATEALLOCATION ca;
  RtlZeroMemory(&ca, sizeof ca);
  ca.Flags.Resource = 1;
  ca.NumAllocations = 1;
  ca.pAllocationInfo = &ai;
  NTSTATUS st = RkgDxgkCreateAllocation(Dev, &ca);
  HANDLE h = ai.hAllocation;
  KCHECK(st == STATUS_SUCCESS && h != NULL && ai.Flags2.ShareBackingStoreWithKmd == 1 && ai.Size == BOARD_BSTOR_SIZE,
    "CreateAllocation(resource, priv flags 0x0080, size 0x%llx): status 0x%08lx, hAllocation %p, Flags2.ShareBackingStoreWithKmd %u, Size 0x%Ix",
    BOARD_BSTOR_SIZE, st, h, (UINT)ai.Flags2.ShareBackingStoreWithKmd, ai.Size);

  BsViewMake(V, Seed);
  DXGKARG_SETALLOCATIONBACKINGSTORE s;
  s.hDriverAllocation = h;
  s.pBackingStore = V->Va;
  st = RkgDxgkSetAllocationBackingStore(Dev, &s);
  KCHECK(st == STATUS_SUCCESS, "SetAllocationBackingStore(%p, view %p): status 0x%08lx", h, V->Va, st);
  return h;
}

static VOID TestBstorViewVsDestroy(VOID)
{
  KmdCaseBegin("bstor-view-vs-destroy");
  PGPU_DEVICE Dev = BstorDevAdd();

  SYS_VIEW v1, v2;
  HANDLE h = BstorAllocWithView(Dev, &v1, 0x11);

  // 换地址（系统让出并丢弃提交之后 Reclaim 以新视图再调一次）
  BsViewMake(&v2, 0x5A);
  (VOID)BstorRace(Dev, h, &v1, 0x11, v2.Va, "SetAllocationBackingStore (new view)");
  RKG_BSTOR_VIEW v;
  UCHAR want[16], got[16];
  SIZE_T done = 0;
  NTSTATUS st;
  BsViewWant(0x5A, want);
  st = RkgBstorAcquire(Dev, NULL, BOARD_BSTOR_LABEL, &v);
  PVOID addr = v.Addr;
  NTSTATUS rd = NT_SUCCESS(st) ? RkgBstorViewRead(&v, BSTOR_OFF, got, sizeof got, &done) : st;
  if (NT_SUCCESS(st)) RkgBstorRelease(&v);
  KCHECK(NT_SUCCESS(st) && addr == v2.Va && rd == STATUS_SUCCESS && memcmp(got, want, sizeof got) == 0,
    "after the address change: RkgBstorAcquire = 0x%08lx, view %p (want the new view %p), read 0x%08lx", st, addr, v2.Va, rd);

  // 销毁（按资源句柄，同开发板上探针的同步销毁）
  (VOID)BstorRace(Dev, h, &v2, 0x5A, NULL, "DestroyAllocation");
  st = RkgBstorAcquire(Dev, NULL, BOARD_BSTOR_LABEL, &v);
  if (NT_SUCCESS(st)) RkgBstorRelease(&v);
  KCHECK(st == STATUS_NOT_FOUND, "after DestroyAllocation: RkgBstorAcquire(label 0x%llx) = 0x%08lx, want STATUS_NOT_FOUND", BOARD_BSTOR_LABEL, st);

  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// ---- 5. 标准分配查询的第二趟核对缓冲长度 ---------------------------------------------------------------------------
// dxgkrnl 先不带缓冲问大小，再带同样大的缓冲问内容。缺陷：第二趟先把两个出参大小写回，随后整块写 88 B 的私有数据，
// 不看调用方给的 AllocationPrivateDriverDataSize，缓冲小于 88 B 时越界写。
// 输入取开发板实测的两个描述（docs/kmd/memory/standard-allocations/testing.md 的“主机单测”一节）：影子表面
// type 2 1920x1080 fmt 21，行距 7680；跨适配器堆 type 4 65536x1 fmt 0 gdi type 7，行距 65536。
#define BOARD_SHADOW_W       1920u
#define BOARD_SHADOW_H       1080u
#define BOARD_SHADOW_FMT     21u        // D3DDDIFMT_A8R8G8B8
#define BOARD_SHADOW_PITCH   7680u
#define BOARD_XA_HEAP_BYTES  65536u
#define STD_PRIV_SIZE        88u        // sizeof(RKG_STD_ALLOC_PRIV)

#define TAG_STD 'tsMS'                  // 内存中依次为 "SMst"

static UCHAR g_StdBufFill = 0xA5u;

// 按给定字节数要一块非分页池缓冲并填满 0xA5：大小不做向上取整，越界写由 ASan 报出。
static UCHAR *StdBufNew(SIZE_T Size)
{
  UCHAR *B = (UCHAR *)ExAllocatePoolZero(NonPagedPoolNx, Size, TAG_STD);
  if (B == NULL) kshim_fail("STUB", "test: cannot allocate a %Iu byte buffer for the private data query", Size);
  memset(B, g_StdBufFill, Size);
  return B;
}

static BOOLEAN StdBufIsFilled(const UCHAR *P, SIZE_T Size)
{
  for (SIZE_T i = 0; i < Size; i++) if (P[i] != g_StdBufFill) return FALSE;
  return TRUE;
}

static VOID TestStdAllocPrivSize(VOID)
{
  KmdCaseBegin("std-alloc-priv-size");
  PGPU_DEVICE Dev = KmdDevAdd();

  // 1. 影子表面：第一趟只回大小
  D3DKMDT_SHADOWSURFACEDATA sd;
  RtlZeroMemory(&sd, sizeof sd);
  sd.Width = BOARD_SHADOW_W;
  sd.Height = BOARD_SHADOW_H;
  sd.Format = (D3DDDIFORMAT)BOARD_SHADOW_FMT;
  DXGKARG_GETSTANDARDALLOCATIONDRIVERDATA g;
  RtlZeroMemory(&g, sizeof g);
  g.StandardAllocationType = D3DKMDT_STANDARDALLOCATION_SHADOWSURFACE;
  g.pCreateShadowSurfaceData = &sd;
  NTSTATUS st = RkgDxgkGetStandardAllocationDriverData(Dev, &g);
  KCHECK(st == STATUS_SUCCESS && g.AllocationPrivateDriverDataSize == STD_PRIV_SIZE && g.pAllocationPrivateDriverData == NULL,
    "size query (shadow surface %ux%u format %u): status 0x%08lx, private data size %u (want %u), buffer %p (want NULL)",
    BOARD_SHADOW_W, BOARD_SHADOW_H, BOARD_SHADOW_FMT, st, g.AllocationPrivateDriverDataSize, STD_PRIV_SIZE, g.pAllocationPrivateDriverData);

  // 2. 第二趟：缓冲 87 B，比第一趟回的 88 B 少 1 B。要求拒绝，缓冲、行距与两个出参大小都不动。
  UCHAR *p87 = StdBufNew(87);
  g.pAllocationPrivateDriverData = p87;
  g.AllocationPrivateDriverDataSize = 87;
  sd.Pitch = 0;
  ULONG mark = KmdLogMark();
  st = RkgDxgkGetStandardAllocationDriverData(Dev, &g);
  KCHECK(st == STATUS_INVALID_PARAMETER && StdBufIsFilled(p87, 87) && sd.Pitch == 0 && g.AllocationPrivateDriverDataSize == 87,
    "data query with a 87 byte buffer: status 0x%08lx (want STATUS_INVALID_PARAMETER), buffer still all 0x%02x %u, "
    "Pitch %u (want 0), private data size %u (want still 87)",
    st, g_StdBufFill, StdBufIsFilled(p87, 87), sd.Pitch, g.AllocationPrivateDriverDataSize);
  KCHECK(KmdLogFind(mark, "rejected (data query)") != NULL && KmdLogFind(mark, "AllocationPrivateDriverDataSize = 87") != NULL,
    "the rejection names the field and its value: 'AllocationPrivateDriverDataSize = 87'");

  // 3. 第二趟：缓冲 88 B，照旧写满并回填行距
  UCHAR *p88 = StdBufNew(88);
  g.pAllocationPrivateDriverData = p88;
  g.AllocationPrivateDriverDataSize = 88;
  sd.Pitch = 0;
  st = RkgDxgkGetStandardAllocationDriverData(Dev, &g);
  KCHECK(st == STATUS_SUCCESS && sd.Pitch == BOARD_SHADOW_PITCH && g.AllocationPrivateDriverDataSize == STD_PRIV_SIZE,
    "data query with a 88 byte buffer: status 0x%08lx, Pitch %u (want %u), private data size %u (want %u)",
    st, sd.Pitch, BOARD_SHADOW_PITCH, g.AllocationPrivateDriverDataSize, STD_PRIV_SIZE);

  // 4. 跨适配器堆：缓冲非空、大小为 0 时拒绝，同一原因之后不再写行；给足 88 B 时受理
  D3DKMDT_GDISURFACEDATA gd;
  RtlZeroMemory(&gd, sizeof gd);
  gd.Width = BOARD_XA_HEAP_BYTES;
  gd.Height = 1;
  gd.Format = D3DDDIFMT_UNKNOWN;
  gd.Type = D3DKMDT_GDISURFACE_TEXTURE_CROSSADAPTER;
  RtlZeroMemory(&g, sizeof g);
  g.StandardAllocationType = D3DKMDT_STANDARDALLOCATION_GDISURFACE;
  g.pCreateGdiSurfaceData = &gd;
  g.pAllocationPrivateDriverData = p88;
  g.AllocationPrivateDriverDataSize = 0;
  mark = KmdLogMark();
  st = RkgDxgkGetStandardAllocationDriverData(Dev, &g);
  KCHECK(st == STATUS_INVALID_PARAMETER && g.AllocationPrivateDriverDataSize == 0,
    "cross-adapter heap (%u bytes, 1 row, format 0, gdi type 7) with a 0 byte buffer: status 0x%08lx (want STATUS_INVALID_PARAMETER), "
    "private data size %u (want still 0)", BOARD_XA_HEAP_BYTES, st, g.AllocationPrivateDriverDataSize);
  KCHECK(KmdLogFind(mark, "rejected (data query)") == NULL,
    "the same reason is not written again after its first line");
  g.AllocationPrivateDriverDataSize = 88;
  gd.Pitch = 0;
  st = RkgDxgkGetStandardAllocationDriverData(Dev, &g);
  KCHECK(st == STATUS_SUCCESS && gd.Pitch == BOARD_XA_HEAP_BYTES,
    "cross-adapter heap with a 88 byte buffer: status 0x%08lx, Pitch %u (want %u)", st, gd.Pitch, BOARD_XA_HEAP_BYTES);

  // 5. 缓冲大于 88 B：只写前 88 B，出参大小回 88
  UCHAR *p96 = StdBufNew(96);
  RtlZeroMemory(&g, sizeof g);
  g.StandardAllocationType = D3DKMDT_STANDARDALLOCATION_SHADOWSURFACE;
  g.pCreateShadowSurfaceData = &sd;
  g.pAllocationPrivateDriverData = p96;
  g.AllocationPrivateDriverDataSize = 96;
  st = RkgDxgkGetStandardAllocationDriverData(Dev, &g);
  KCHECK(st == STATUS_SUCCESS && g.AllocationPrivateDriverDataSize == STD_PRIV_SIZE && StdBufIsFilled(p96 + STD_PRIV_SIZE, 8),
    "data query with a 96 byte buffer: status 0x%08lx, private data size %u (want %u), bytes %u to 95 still all 0x%02x %u",
    st, g.AllocationPrivateDriverDataSize, STD_PRIV_SIZE, STD_PRIV_SIZE, g_StdBufFill, StdBufIsFilled(p96 + STD_PRIV_SIZE, 8));

  ExFreePool(p87);
  ExFreePool(p88);
  ExFreePool(p96);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// ---- 6. MCU_READ 整段读取持 McuWinLock --------------------------------------------------------------------------------
// 诊断 Escape 0x80F 按 MCU 虚拟地址读内存：每页走一次表，再逐字读驱动为 MCU 映射的那段内存。AS0 页表的运行期改动（MCU
// 内核窗口的映射与撤销）在 vm.c 里持 Eng->McuWinLock 改表与页。缺陷：查询不取这把锁，读到一半页表被改，返回的字节来自
// 改动前后的两次映射。测试：一条线程持 McuWinLock 不放，另一条线程照 Escape 的次序（先取 Dev->CtlLock）调
// GpuQueryMcuRead，要求它停在等锁上；持锁方放锁之后它才返回。锁的先后由 kshim 的锁序图核对（AB-BA 即违例退出）。
// 主机上 Dev->Mmu.Built 为假（固件不装载），走表那一步回 STATUS_INVALID_PARAMETER，出参缓冲一个字节也不写。
// 输入取开发板实测：MCU VA 0x04000000 起 64 字节、返回 shared 段控制区的内容
// （docs/kmd/firmware/address-space/testing.md 的判据）。
#define BOARD_MCU_VA        0x04000000ull
#define BOARD_MCU_LEN       64u       // 4 的倍数、一页之内
#define MCU_READ_BLOCK_MS   300       // 查询应当被挡住的观察时长：远大于查询本身的耗时
#define MCU_FILL            0xA5u     // 出参缓冲的填充值：一个字节都不该被写

typedef struct {
  PRKG_ENGINE Eng;
  KEVENT      Holding;      // 已持 McuWinLock
  KEVENT      Release;      // 主线程放行
} MCUWIN_HOLDER;

static VOID McuWinHolder(PVOID Ctx)
{
  MCUWIN_HOLDER *h = (MCUWIN_HOLDER *)Ctx;
  RkgLockAcquire(&h->Eng->McuWinLock);
  KeSetEvent(&h->Holding, 0, FALSE);
  (VOID)KeWaitForSingleObject(&h->Release, Executive, KernelMode, FALSE, NULL);
  RkgLockRelease(&h->Eng->McuWinLock);
}

typedef struct {
  PGPU_DEVICE Dev;
  NTSTATUS    St;
  UCHAR       Out[BOARD_MCU_LEN];
  KEVENT      Returned;     // 查询返回
} MCU_READ_CALL;

static VOID McuReadThread(PVOID Ctx)
{
  MCU_READ_CALL *c = (MCU_READ_CALL *)Ctx;
  RK3588GPU_MCU_READ_IN in;

  RtlZeroMemory(&in, sizeof in);
  in.McuVa = BOARD_MCU_VA;
  in.Length = BOARD_MCU_LEN;
  RkgLockAcquire(&c->Dev->CtlLock);               // Escape 0x80F 的次序：先操作锁，再查询
  c->St = GpuQueryMcuRead(c->Dev, &in, c->Out);
  RkgLockRelease(&c->Dev->CtlLock);
  KeSetEvent(&c->Returned, 0, FALSE);
}

static BOOLEAN McuOutIsFilled(const UCHAR *P, ULONG Len)
{
  for (ULONG i = 0; i < Len; i++) if (P[i] != MCU_FILL) return FALSE;
  return TRUE;
}

static VOID TestMcuReadWaitsMcuWin(VOID)
{
  KmdCaseBegin("mcu-read-waits-mcuwin");
  PGPU_DEVICE Dev = MemDevAdd();
  PRKG_ENGINE Eng = RkgEng(Dev);
  ULONG       hw = Dev->HwState;

  // 固件已装载是查询的第一项入参判定；AS0 页表在主机上不建
  Dev->HwState = RK3588GPU_HW_FW_LOADED;
  KCHECK(Eng != NULL && !Dev->Mmu.Built,
    "device %p: engine context %p, AS0 page table built %u (false on the host), HwState %lu",
    Dev, Eng, Dev->Mmu.Built, Dev->HwState);

  MCUWIN_HOLDER h;
  MCU_READ_CALL c;
  RtlZeroMemory(&h, sizeof h);
  RtlZeroMemory(&c, sizeof c);
  h.Eng = Eng;
  KeInitializeEvent(&h.Holding, NotificationEvent, FALSE);
  KeInitializeEvent(&h.Release, NotificationEvent, FALSE);
  c.Dev = Dev;
  memset(c.Out, MCU_FILL, sizeof c.Out);
  KeInitializeEvent(&c.Returned, NotificationEvent, FALSE);

  // 1. 一条线程持 McuWinLock
  PVOID th = kshim_thread_start(McuWinHolder, &h);
  LARGE_INTEGER t;
  t.QuadPart = -10LL * 1000 * 5000;
  NTSTATUS held = KeWaitForSingleObject(&h.Holding, Executive, KernelMode, FALSE, &t);

  // 2. 另一条线程持 CtlLock 调查询：它要在 McuWinLock 上等
  PVOID tr = kshim_thread_start(McuReadThread, &c);
  t.QuadPart = -10LL * 1000 * MCU_READ_BLOCK_MS;
  NTSTATUS early = KeWaitForSingleObject(&c.Returned, Executive, KernelMode, FALSE, &t);
  KCHECK(held == STATUS_SUCCESS && early == STATUS_TIMEOUT,
    "GpuQueryMcuRead on another thread while a thread holds Eng->McuWinLock: it %s within %d ms (McuVa 0x%llx, %u bytes); "
    "the query must wait for the lock that the AS0 page table writers hold", early == STATUS_TIMEOUT ? "did not return" : "returned",
    MCU_READ_BLOCK_MS, BOARD_MCU_VA, BOARD_MCU_LEN);

  // 3. 放锁：查询返回，主机上没有页表，回参数无效且不写出参
  KeSetEvent(&h.Release, 0, FALSE);
  kshim_thread_join(th);
  kshim_thread_join(tr);
  KCHECK(c.St == STATUS_INVALID_PARAMETER && McuOutIsFilled(c.Out, sizeof c.Out),
    "after the lock was released: GpuQueryMcuRead = 0x%08lx (want STATUS_INVALID_PARAMETER: the AS0 page table is not built), "
    "%u byte(s) of the output still all 0x%02x %u", c.St, (ULONG)sizeof c.Out, MCU_FILL, McuOutIsFilled(c.Out, sizeof c.Out));
  KCHECK(kshim_lock_order_known(&Dev->CtlLock, &Eng->McuWinLock),
    "the lock order graph has Dev->CtlLock -> Eng->McuWinLock (Escape takes the operation lock first); no AB-BA violation");

  Dev->HwState = hw;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// ---- 7. 共享后备存储：写入经锁住页的 MDL 与它的系统映射 ---------------------------------------------------------------
// 0x816 的写一步在锁下先核对读，再锁住这几页、把锁住的页另映射一份，只经这份映射写，写完解除映射、解锁、释放 MDL。
// 缺陷：写入按记下的视图地址直接写，核对读与写入之间系统解除视图时写进已经解除的系统地址（内核里即缺页蓝屏）。
// 测试先按开发板实测的两次调用核对正常路径（写透、越界拒绝），再摆出那个窗口：锁住之后按系统的做法解除视图，经锁住的
// 映射写仍然有效（AddressSanitizer 不报），解锁之后重新映射视图读到写入的内容。
// 输入取开发板实测：64 KiB 分配、私有标志 0x0080、Label 0x214CB5737B86、Offset 0 的写透与越界偏移 65528
// （docs/kmd/memory/shared-backing-store/testing.md 的 kmtprobe bstor 判据与验证记录里的内核日志行）。
// 设想值：第 2 步的跨页偏移 0xFF8（16 字节跨两页时 MDL 描述两页；理由：核对映射的首字节页内偏移），第 4、5 步的图样 C。
#define BSTOR_XPAGE_OFF 0xFF8u     // 设想值：16 字节跨第 0 页与第 1 页
#define BSTOR_TAIL_OFF  65528u     // 开发板实测：kmtprobe bstor 的 offset_guard（Offset + 16 越过分配末尾）

static VOID TestBstorWriteLocksPages(VOID)
{
  KmdCaseBegin("bstor-write-locks-pages");
  PGPU_DEVICE Dev = BstorDevAdd();
  SYS_VIEW V;
  HANDLE h = BstorAllocWithView(Dev, &V, 0x11);      // 第 i 字节为 (i * 7 + 0x11) & 0xFF
  RKG_BSTOR_VIEW v;
  UCHAR pat[16];
  SIZE_T done = 0;
  NTSTATUS st = RkgBstorAcquire(Dev, NULL, BOARD_BSTOR_LABEL, &v);
  KCHECK(NT_SUCCESS(st) && v.Addr == V.Va && v.Size == BOARD_BSTOR_SIZE,
    "RkgBstorAcquire(label 0x%llx) = 0x%08lx: view %p (want %p), size 0x%llx", BOARD_BSTOR_LABEL, st, v.Addr, V.Va, v.Size);

  // 1. 开发板实测的写透（kmtprobe bstor 的 write_through）：Offset 0，16 字节图样 B
  for (ULONG i = 0; i < 16; i++) pat[i] = (UCHAR)(0xB0u + i);
  st = RkgBstorViewWrite(&v, 0, pat, sizeof pat, &done);
  KCHECK(st == STATUS_SUCCESS && done == sizeof pat,
    "write 16 bytes of pattern B at offset 0 (board: write_through): status 0x%08lx, %Iu/16 bytes", st, done);
  KCHECK(memcmp(V.Va, pat, sizeof pat) == 0 && V.Va[16] == (UCHAR)(16u * 7u + 0x11u),
    "the first 16 bytes of the view are pattern B (first 0x%02x, last 0x%02x), byte 16 is 0x%02x (want 0x%02x): "
    "the write stops at the range", V.Va[0], V.Va[15], V.Va[16], (UCHAR)(16u * 7u + 0x11u));

  // 2. 跨页（设想值）：16 字节跨第 0 页与第 1 页
  for (ULONG i = 0; i < 16; i++) pat[i] = (UCHAR)(0xA0u + i);
  UCHAR before = V.Va[BSTOR_XPAGE_OFF - 1u];
  UCHAR after = V.Va[BSTOR_XPAGE_OFF + 16u];
  st = RkgBstorViewWrite(&v, BSTOR_XPAGE_OFF, pat, sizeof pat, &done);
  KCHECK(st == STATUS_SUCCESS && done == sizeof pat,
    "write 16 bytes of pattern A at offset 0x%x (crosses the %u byte page boundary): status 0x%08lx, %Iu/16 bytes",
    BSTOR_XPAGE_OFF, (ULONG)PAGE_SIZE, st, done);
  KCHECK(memcmp(V.Va + BSTOR_XPAGE_OFF, pat, sizeof pat) == 0 && V.Va[BSTOR_XPAGE_OFF - 1u] == before &&
         V.Va[BSTOR_XPAGE_OFF + 16u] == after,
    "after the cross-page write: 0x%x..0x%x is pattern A, offset 0x%x is still 0x%02x (want 0x%02x) and offset 0x%x still "
    "0x%02x (want 0x%02x)", BSTOR_XPAGE_OFF, BSTOR_XPAGE_OFF + 15u, BSTOR_XPAGE_OFF - 1u, V.Va[BSTOR_XPAGE_OFF - 1u], before,
    BSTOR_XPAGE_OFF + 16u, V.Va[BSTOR_XPAGE_OFF + 16u], after);

  // 3. 开发板实测的越界偏移 65528（kmtprobe bstor 的 offset_guard）：写函数自己的参数核对
  UCHAR tail[8];
  RtlCopyMemory(tail, V.Va + BSTOR_TAIL_OFF, sizeof tail);
  for (ULONG i = 0; i < 16; i++) pat[i] = (UCHAR)(0xD0u + i);
  done = 0x5A;
  st = RkgBstorViewWrite(&v, BSTOR_TAIL_OFF, pat, sizeof pat, &done);
  KCHECK(st == STATUS_INVALID_PARAMETER && done == 0 && memcmp(V.Va + BSTOR_TAIL_OFF, tail, sizeof tail) == 0,
    "write 16 bytes at offset %lu (the allocation is 0x%llx bytes): status 0x%08lx (want STATUS_INVALID_PARAMETER), "
    "%Iu bytes counted (want 0), the last 8 bytes of the view are unchanged", (ULONG)BSTOR_TAIL_OFF, BOARD_BSTOR_SIZE, st, done);

  // 4. 锁页之后系统解除视图：锁住的映射仍在，经它写；解锁之后两份资源都收回
  RKG_BSTOR_LOCKED lk;
  UCHAR c[16];
  for (ULONG i = 0; i < 16; i++) c[i] = (UCHAR)(0xC0u + i);
  st = RkgBstorViewLockRange(&v, BSTOR_OFF, sizeof c, &lk);
  KCHECK(st == STATUS_SUCCESS && lk.Mdl != NULL && lk.Sys != NULL,
    "RkgBstorViewLockRange(offset 0x%x, 16 bytes): status 0x%08lx, MDL %p, system mapping %p", BSTOR_OFF, st, lk.Mdl, lk.Sys);
  MmUnmapLockedPages(V.Va, V.Mdl);          // 系统的做法：只解除视图的映射，不还页
  RtlCopyMemory(lk.Sys, c, sizeof c);       // 锁住的页还在锁住的映射里，按 View->Addr 写才会落到已解除的系统地址
  RkgBstorViewUnlockRange(&lk);
  KCHECK(lk.Mdl == NULL && lk.Sys == NULL,
    "RkgBstorViewUnlockRange after writing 16 bytes of pattern C through the locked mapping while the view was unmapped: "
    "MDL %p, system mapping %p (want NULL and NULL)", lk.Mdl, lk.Sys);

  // 5. 视图已经解除时再写：核对读读不到，一个字节也不写
  done = 0x5A;
  st = RkgBstorViewWrite(&v, BSTOR_OFF, c, sizeof c, &done);
  KCHECK(st == STATUS_ACCESS_VIOLATION && done == 0,
    "RkgBstorViewWrite while the view is unmapped: status 0x%08lx (want 0x%08lx), %Iu bytes written (want 0)", st,
    (NTSTATUS)STATUS_ACCESS_VIOLATION, done);

  // 6. 重新映射视图：第 4 步经锁住的映射写进了视图的页
  PUCHAR back = (PUCHAR)MmMapLockedPagesSpecifyCache(V.Mdl, KernelMode, MmCached, NULL, FALSE, NormalPagePriority);
  KCHECK(back != NULL && memcmp(back + BSTOR_OFF, c, sizeof c) == 0,
    "view remapped at %p (it was %p): offset 0x%x..0x%x is pattern C, so the write through the locked mapping reached the "
    "pages of the view", back, V.Va, BSTOR_OFF, BSTOR_OFF + 15u);
  V.Va = back;

  // 7. 收尾：放手、销毁分配、还视图的页；kshim 在用例结束时核对 MDL、池与页 0 泄漏
  RkgBstorRelease(&v);
  DXGKARG_DESTROYALLOCATION d;
  RtlZeroMemory(&d, sizeof d);
  d.NumAllocations = 1;
  d.pAllocationList = &h;
  d.hResource = h;
  d.Flags.DestroyResource = 1;
  st = RkgDxgkDestroyAllocation(Dev, &d);
  KCHECK(st == STATUS_SUCCESS, "DestroyAllocation(%p, DestroyResource): status 0x%08lx", h, st);
  BsViewDrop(&V);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}


// ---- 8. 分块堆：初始块的链、首块、增长的回复编码与回收（heap.c；照 kbase 的 init_chunk / link_chunk） ----------------
// 开发板实测（zink 的 glbench -s fill，第 9 次建堆）：堆上下文 0x200000（128 × 64 B，L2_FEATURES 0x07120306），
// 2 × 2048 KiB、上限 64、target in flight 65535，两个初始块依次分在 0x400000、0x600000；固件报 vt_start 4 vt_end 3
// frag_end 3 时增长出第 3 块 0x800000，回复 800200。页错误时的块头读数（vm 14）：0x600000 的 next 是 0000000000800200，
// 0x400000 与 0x800000 的 next 是 0——那是固件与分块器改写之后的现场，不是建堆时的链。
// 判据：首块是最早分配的 0x400000；它的 next 指向 0x600000（编码 600200），最后一个初始块与增长出来的块 next 为 0；
// 块头 64 字节全部写零（其余 next 以外的 7 个字为 0）；heap context 按步长清零且映射为不共享；增长的块挂在表尾。
#define HEAP_CTX_VA   0x200000ull
#define HEAP_CHUNK_SZ (2048u * 1024u)
#define HEAP_L2_FEAT  0x07120306u

static VOID HeapStubBegin(const ULONG64 *Va, ULONG Count)
{
  RtlZeroMemory(&g_Kbo, sizeof(g_Kbo));
  g_Kbo.On = TRUE;
  g_Kbo.Count = Count;
  for (ULONG i = 0; i < Count; i++) g_Kbo.Va[i] = Va[i];
}

static VOID HeapVmInit(RKG_VM *Vm, PRKG_ENGINE Eng, ULONG Id)
{
  RtlZeroMemory(Vm, sizeof(*Vm));
  Vm->Eng = Eng;
  Vm->Id = Id;
  Vm->Ref = 1;                                       // 归测试：建堆与池各取各放，测试结束时仍是 1
  RkgLockInit(&Vm->HeapLock);
}

static BOOLEAN HeapHdrRestZero(ULONG n)
{
  for (ULONG w = 1; w < JS_HEAP_CHUNK_HDR_SIZE / sizeof(ULONG64); w++) {
    if (g_Kbo.Mem[n][w] != 0) return FALSE;
  }
  return TRUE;
}

static VOID TestHeapChainBoard(VOID)
{
  static const ULONG64 Va[] = { HEAP_CTX_VA, 0x400000ull, 0x600000ull, 0x800000ull, 0xA00000ull, 0xC00000ull };
  PGPU_DEVICE    Dev;
  PRKG_ENGINE    Eng;
  RKG_VM         Vm;
  RKG_HEAP_POOL *Pool;
  RKG_HEAP      *Heap;
  ULONG64        New = 0;
  NTSTATUS       St;
  ULONG          Mark;
  struct rkgpu_panthor_tiler_heap_create Args;

  KmdCaseBegin("heap-chain-board");
  Dev = MemDevAdd();
  Eng = RkgEng(Dev);
  Eng->GpuInfo.l2_features = HEAP_L2_FEAT;
  Eng->KboInit = RKG_KBO_INIT_FLUSH;
  Eng->HeapCtxShare = RKG_HEAP_CTX_SHARE_NONE;
  HeapStubBegin(Va, RTL_NUMBER_OF(Va));
  HeapVmInit(&Vm, Eng, 14u);

  RtlZeroMemory(&Args, sizeof(Args));
  Args.initial_chunk_count = 2;
  Args.chunk_size = HEAP_CHUNK_SZ;
  Args.max_chunks = 64;
  Args.target_in_flight = 65535;
  Mark = KmdLogMark();
  St = RkgHeapEscCreate(&Vm, &Args);
  KCHECK(St == STATUS_SUCCESS && Args.handle == 0 && Args.tiler_heap_ctx_gpu_va == HEAP_CTX_VA &&
         Args.first_heap_chunk_gpu_va == 0x400000ull &&
         KmdLogFind(Mark, "heap: vm 14 heap 0 created: 2 x 2048 KiB (max 64, target 65535), ctx 200000 first chunk 400000") != NULL,
    "heap-chain-board: create 2 x 2048 KiB: status 0x%08lx, handle %u, ctx %llx, first chunk %llx (want the oldest, 400000)",
    St, Args.handle, Args.tiler_heap_ctx_gpu_va, Args.first_heap_chunk_gpu_va);
  KCHECK(KboNext(1) == 0x600200ull && KboNext(2) == 0,
    "heap-chain-board: initial chain 400000 -> %llx, 600000 -> %llx (want 600200 and 0)", KboNext(1), KboNext(2));
  KCHECK(HeapHdrRestZero(1) && HeapHdrRestZero(2) && g_Kbo.Mem[1][JS_HEAP_CHUNK_HDR_SIZE / sizeof(ULONG64)] == 0xA5A5A5A5A5A5A5A5ull,
    "heap-chain-board: the 64-byte chunk headers are zeroed (words 1..7), the body after them is left alone");
  KCHECK(g_Kbo.Mem[0][0] == 0 && g_Kbo.Mem[0][7] == 0 && g_Kbo.Mem[0][8] == 0xA5A5A5A5A5A5A5A5ull &&
         g_Kbo.Flags[0] == (RKG_KBO_NOEXEC | RKG_KBO_NONSHARE) &&
         KmdLogFind(Mark, "heap: vm 14 pool created: contexts 200000 (128 x 64 B, non-shareable)") != NULL,
    "heap-chain-board: heap context 0 cleared over one 64-byte stride, mapped with flags %lx (want NOEXEC | NONSHARE %lx)",
    g_Kbo.Flags[0], (ULONG)(RKG_KBO_NOEXEC | RKG_KBO_NONSHARE));

  // 增长：开发板实测 vt_start 4 vt_end 3 frag_end 3 → in flight 1、pending 0
  Pool = Vm.HeapPool;
  Heap = (Pool != NULL) ? Pool->Heaps[0] : NULL;
  Mark = KmdLogMark();
  St = (Pool != NULL) ? RkgHeapGrow(Pool, HEAP_CTX_VA, 1, 0, &New) : STATUS_UNSUCCESSFUL;
  KCHECK(St == STATUS_SUCCESS && New == 0x800200ull && KboNext(3) == 0 && KboNext(2) == 0 && KboNext(1) == 0x600200ull &&
         HeapHdrRestZero(3) && Heap != NULL && Heap->ChunkCount == 3 &&
         CONTAINING_RECORD(Heap->Chunks.Blink, RKG_HEAP_CHUNK, Link)->Kbo->GpuVa == 0x800000ull &&
         CONTAINING_RECORD(Heap->Chunks.Flink, RKG_HEAP_CHUNK, Link)->Kbo->GpuVa == 0x400000ull &&
         KmdLogFind(Mark, "heap: vm 14 heap 0 grew to 3 chunks (in flight 1), new chunk 800000") != NULL,
    "heap-chain-board: grow replies %llx (want 800200, status 0x%08lx); the new chunk is not linked (next %llx) and the "
    "initial chain is unchanged (400000 -> %llx, 600000 -> %llx)", New, St, KboNext(3), KboNext(1), KboNext(2));

  // 页错误时缺省写的堆行（vm.c 的 RkgVmPfHeapLog → RkgHeapPfLog，行首 pfheap）：块头换成页错误时的开发板实测读数
  // （0x600000 的 next 是 800200，另两块与上下文首字为 0），出错地址取开发板实测的 0x10463000000。块按表序从旧到新写，
  // next 解成块地址与块大小。核完换回建堆时的链，后面的回收不受影响。
  {
    ULONG64 Saved[3] = { g_Kbo.Mem[1][0], g_Kbo.Mem[2][0], g_Kbo.Mem[3][0] };

    g_Kbo.Mem[1][0] = 0;
    g_Kbo.Mem[2][0] = 0x800200ull;
    g_Kbo.Mem[3][0] = 0;
    Mark = KmdLogMark();
    RkgHeapPfLog(&Vm, "pfheap", 1u, 0x10463000000ull);
    KCHECK(KmdLogFind(Mark, "pfheap #1 heap 0 ctx 200000 (vm 14 fault va 10463000000; 3 of 64 chunk(s) x 2048 KiB, target in "
                            "flight 65535): 0000000000000000") != NULL &&
           KmdLogFind(Mark, "pfheap #1 heap 0 chunk 0 seq 1 at 400000 (vm 14): next 0 size 0 KiB; hdr 0000000000000000") != NULL &&
           KmdLogFind(Mark, "pfheap #1 heap 0 chunk 1 seq 2 at 600000 (vm 14): next 800000 size 2048 KiB; hdr 0000000000800200 "
                            "0000000000000000") != NULL &&
           KmdLogFind(Mark, "pfheap #1 heap 0 chunk 2 seq 3 at 800000 (vm 14): next 0 size 0 KiB; hdr 0000000000000000") != NULL &&
           KmdLogCount(Mark, "pfheap #1 ") == 4u && KmdLogFind(Mark, "pfscan") == NULL,
      "heap-chain-board: [board] the page fault heap lines: one context line and three chunk lines oldest first, 600000 -> "
      "800000 (2048 KiB), %lu pfheap line(s) (want 4)", KmdLogCount(Mark, "pfheap #1 "));
    g_Kbo.Mem[1][0] = Saved[0];
    g_Kbo.Mem[2][0] = Saved[1];
    g_Kbo.Mem[3][0] = Saved[2];
  }

  // 回收：组在分块期间离槽、新块挂不上时还回堆（group.c 的 RkgHeapReturnChunk 调用），按编码后的地址找块
  St = RkgHeapReturnChunk(Pool, HEAP_CTX_VA, New);
  KCHECK(St == STATUS_SUCCESS && Heap->ChunkCount == 2 && g_Kbo.Freed[3] && !g_Kbo.Freed[1] && !g_Kbo.Freed[2] &&
         RkgHeapReturnChunk(Pool, HEAP_CTX_VA, New) == STATUS_INVALID_PARAMETER &&
         RkgHeapReturnChunk(Pool, HEAP_CTX_VA + 64u, 0x600200ull) == STATUS_INVALID_PARAMETER,
    "heap-chain-board: the unlinked chunk goes back (status 0x%08lx, %lu chunks); a second return and a return to a heap that "
    "does not exist are refused", St, Heap->ChunkCount);

  // 到上限的堆（2 × 2048 KiB、上限 2）：不再分块，被拒行按分配次序从旧到新写块头
  RtlZeroMemory(&Args, sizeof(Args));
  Args.initial_chunk_count = 2;
  Args.chunk_size = HEAP_CHUNK_SZ;
  Args.max_chunks = 2;
  Args.target_in_flight = 65535;
  St = RkgHeapEscCreate(&Vm, &Args);
  Mark = KmdLogMark();
  New = 0x1234;
  NTSTATUS Gs = RkgHeapGrow(Pool, HEAP_CTX_VA + 64u, 1, 0, &New);
  KCHECK(St == STATUS_SUCCESS && Args.handle == 1 && Args.first_heap_chunk_gpu_va == 0xA00000ull && KboNext(4) == 0xC00200ull &&
         KboNext(5) == 0 && Gs == STATUS_INSUFFICIENT_RESOURCES && New == 0 &&
         KmdLogFind(Mark, "refusal #1 chunk headers [0..1] (oldest first, va>>12 > next>>12): a00>c00 c00>0") != NULL,
    "heap-chain-board: a heap at its limit (2 of 2) refuses to grow: status 0x%08lx, reply %llx; first chunk %llx", Gs, New,
    Args.first_heap_chunk_gpu_va);

  RkgHeapPoolDestroy(&Vm);
  KCHECK(g_Kbo.Live == 0 && Vm.HeapPool == NULL && Vm.Ref == 1,
    "heap-chain-board: destroying the pool frees every kernel BO (%lu left), VM references back to %ld", g_Kbo.Live, Vm.Ref);
  g_Kbo.On = FALSE;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// Parameters\HeapCtxShare = 1（上板对照）：heap context 照 panthor 映射成内部共享，不带 NONSHARE
static VOID TestHeapCtxShare(VOID)
{
  static const ULONG64 Va[] = { HEAP_CTX_VA, 0x400000ull };
  PGPU_DEVICE Dev;
  PRKG_ENGINE Eng;
  RKG_VM      Vm;
  NTSTATUS    St;
  ULONG       Mark;
  struct rkgpu_panthor_tiler_heap_create Args;

  KmdCaseBegin("heap-ctx-share-inner");
  Dev = MemDevAdd();
  Eng = RkgEng(Dev);
  Eng->GpuInfo.l2_features = HEAP_L2_FEAT;
  Eng->KboInit = RKG_KBO_INIT_FLUSH;
  Eng->HeapCtxShare = RKG_HEAP_CTX_SHARE_INNER;
  HeapStubBegin(Va, RTL_NUMBER_OF(Va));
  HeapVmInit(&Vm, Eng, 14u);
  RtlZeroMemory(&Args, sizeof(Args));
  Args.initial_chunk_count = 1;
  Args.chunk_size = HEAP_CHUNK_SZ;
  Args.max_chunks = 64;
  Args.target_in_flight = 65535;
  Mark = KmdLogMark();
  St = RkgHeapEscCreate(&Vm, &Args);
  KCHECK(St == STATUS_SUCCESS && g_Kbo.Flags[0] == RKG_KBO_NOEXEC && g_Kbo.Flags[1] == RKG_KBO_NOEXEC &&
         Args.first_heap_chunk_gpu_va == 0x400000ull && KboNext(1) == 0 &&
         KmdLogFind(Mark, "contexts 200000 (128 x 64 B, inner shareable)") != NULL,
    "heap-ctx-share-inner: status 0x%08lx, context flags %lx, chunk flags %lx (want NOEXEC %lx for both)", St, g_Kbo.Flags[0],
    g_Kbo.Flags[1], (ULONG)RKG_KBO_NOEXEC);
  RkgHeapPoolDestroy(&Vm);
  KCHECK(g_Kbo.Live == 0, "heap-ctx-share-inner: every kernel BO freed (%lu left)", g_Kbo.Live);
  g_Kbo.On = FALSE;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}
// Parameters\PfHeapAll（增量渲染页错误的一次性探针）：超过 16 块的堆。开关关时页错误的堆行只写前 16 块并有
// "more chunk(s) not shown"一行，与原来逐字节相同；开时写满（至多 64 块）。Polygon List 所在块的头尾各 256 字节
// （RkgHeapPfChunkEdges）的取值等于块里的哨兵。块大小取最小的 128 KiB（JS_HEAP_CHUNK_MIN），20 块；地址与哨兵是设想值。
#define HEAP_MANY_CHUNKS  20u
#define HEAP_MANY_SZ      JS_HEAP_CHUNK_MIN
static VOID TestHeapPfAllChunks(VOID)
{
  ULONG64        Va[HEAP_MANY_CHUNKS + 1u];
  PGPU_DEVICE    Dev;
  PRKG_ENGINE    Eng;
  RKG_VM         Vm;
  RKG_HEAP_POOL *Pool;
  NTSTATUS       St = STATUS_SUCCESS;
  ULONG64        New = 0;
  ULONG          Mark;
  ULONG          Lines;
  ULONG          i;
  CHAR           Want[160];
  struct rkgpu_panthor_tiler_heap_create Args;

  KmdCaseBegin("heap-pf-all-chunks");
  Va[0] = HEAP_CTX_VA;
  for (i = 1; i <= HEAP_MANY_CHUNKS; i++) Va[i] = 0x1000000ull + (ULONG64)(i - 1u) * HEAP_MANY_SZ;
  Dev = MemDevAdd();
  Eng = RkgEng(Dev);
  Eng->GpuInfo.l2_features = HEAP_L2_FEAT;
  Eng->KboInit = RKG_KBO_INIT_FLUSH;
  Eng->HeapCtxShare = RKG_HEAP_CTX_SHARE_NONE;
  HeapStubBegin(Va, RTL_NUMBER_OF(Va));
  g_Kbo.Whole = TRUE;
  HeapVmInit(&Vm, Eng, 21u);
  RtlZeroMemory(&Args, sizeof(Args));
  Args.initial_chunk_count = 2;
  Args.chunk_size = HEAP_MANY_SZ;
  Args.max_chunks = 64;
  Args.target_in_flight = 65535;
  St = RkgHeapEscCreate(&Vm, &Args);
  Pool = Vm.HeapPool;
  for (i = 2; i < HEAP_MANY_CHUNKS && NT_SUCCESS(St) && Pool != NULL; i++) {
    St = RkgHeapGrow(Pool, HEAP_CTX_VA, 1, 0, &New);
  }
  KCHECK(NT_SUCCESS(St) && Pool != NULL && Pool->Heaps[0] != NULL && Pool->Heaps[0]->ChunkCount == HEAP_MANY_CHUNKS,
    "heap-pf-all-chunks: %u chunks of 128 KiB (status 0x%08lx, %lu chunk(s))", HEAP_MANY_CHUNKS, St,
    (Pool != NULL && Pool->Heaps[0] != NULL) ? Pool->Heaps[0]->ChunkCount : 0u);
  // 块 5（0x1080000）的头尾填哨兵：头 256 字节第 i 个字 0x11110000_00000000 + i，尾 256 字节 0x22220000_00000000 + i
  {
    volatile ULONG64 *C = (volatile ULONG64 *)g_Kbo.Kbo[5].Cpu;
    ULONG             T = HEAP_MANY_SZ / 8u - 32u;

    for (i = 0; i < 32u; i++) {
      C[i] = 0x1111000000000000ull + i;
      C[T + i] = 0x2222000000000000ull + i;
    }
  }

  // 关：只写 16 块，第 17 块起一行带过（与原来逐字节相同）
  Eng->PfHeapAll = 0;
  Mark = KmdLogMark();
  RkgHeapPfLog(&Vm, "pfheap", 2u, 0x810430018100ull);
  KCHECK(KmdLogCount(Mark, "pfheap #2 heap 0 chunk ") == 16u &&
         KmdLogFind(Mark, "pfheap #2 heap 0 chunk 15 seq 16 at 11e0000 (vm 21)") != NULL &&
         KmdLogFind(Mark, "pfheap #2 heap 0 chunk 16 ") == NULL &&
         KmdLogFind(Mark, "pfheap #2 heap 0: 4 more chunk(s) not shown (at most 16 per heap, vm 21)") != NULL,
    "heap-pf-all-chunks: PfHeapAll 0 writes 16 chunk lines (%lu) and one 'more chunk(s) not shown' line",
    KmdLogCount(Mark, "pfheap #2 heap 0 chunk "));
  // 开：写满 20 块，不再有带过的一行
  Eng->PfHeapAll = 1;
  Mark = KmdLogMark();
  RkgHeapPfLog(&Vm, "pfheap", 3u, 0x810430018100ull);
  KCHECK(KmdLogCount(Mark, "pfheap #3 heap 0 chunk ") == HEAP_MANY_CHUNKS &&
         KmdLogFind(Mark, "pfheap #3 heap 0 chunk 19 seq 20 at 1260000 (vm 21)") != NULL &&
         KmdLogFind(Mark, "more chunk(s) not shown") == NULL,
    "heap-pf-all-chunks: PfHeapAll 1 writes all %u chunk lines (%lu) and no 'not shown' line", HEAP_MANY_CHUNKS,
    KmdLogCount(Mark, "pfheap #3 heap 0 chunk "));

  // 块的头尾：Polygon List 落在块 5 里（0x1080000 + 0x9f5480 的低 17 位）
  Mark = KmdLogMark();
  Lines = RkgHeapPfChunkEdges(&Vm, 0x1095480ull, 4u, 4u);
  KCHECK(Lines == 8u && KmdLogCount(Mark, "pfdump #4 cs4 polygon list 1095480 chunk 1080000 head +") == 4u &&
         KmdLogCount(Mark, "pfdump #4 cs4 polygon list 1095480 chunk 1080000 tail +") == 4u &&
         KmdLogFind(Mark, "pfdump #4 cs4 polygon list 1095480 chunk 1080000 head +0: 1111000000000000 1111000000000001 "
                          "1111000000000002 1111000000000003 1111000000000004 1111000000000005 1111000000000006 1111000000000007") != NULL &&
         KmdLogFind(Mark, "pfdump #4 cs4 polygon list 1095480 chunk 1080000 head +c0: 1111000000000018 ") != NULL &&
         KmdLogFind(Mark, "pfdump #4 cs4 polygon list 1095480 chunk 1080000 tail +1ff00: 2222000000000000 2222000000000001 ") != NULL &&
         KmdLogFind(Mark, "pfdump #4 cs4 polygon list 1095480 chunk 1080000 tail +1ffc0: 2222000000000018 2222000000000019 "
                          "222200000000001a 222200000000001b 222200000000001c 222200000000001d 222200000000001e 222200000000001f") != NULL,
    "heap-pf-all-chunks: the head and tail 256 bytes of chunk 1080000 are the sentinels (%lu line(s), want 8)", Lines);
  Mark = KmdLogMark();
  Lines = RkgHeapPfChunkEdges(&Vm, 0x10463000000ull, 4u, 4u);
  (VOID)RtlStringCbPrintfA(Want, sizeof Want, "pfdump #4 cs4 polygon list 10463000000: not in a tiler heap chunk of vm 21");
  KCHECK(Lines == 1u && KmdLogFind(Mark, Want) != NULL,
    "heap-pf-all-chunks: an address outside every chunk writes one line (%lu): '%s'", Lines, Want);

  Eng->PfHeapAll = 0;
  RkgHeapPoolDestroy(&Vm);
  KCHECK(g_Kbo.Live == 0, "heap-pf-all-chunks: every kernel BO freed (%lu left)", g_Kbo.Live);
  g_Kbo.Whole = FALSE;
  g_Kbo.On = FALSE;
  KmdDevRemove(Dev);
  KmdCaseEnd();
}
// ---- 9. 排队的分页记录晚于撤表 / 进程销毁执行 ----------------------------------------------------------------------------
// 硬件调度下系统上下文的分页提交晚于 BuildPagingBuffer 执行：提交在 DISPATCH 到达时拷一份命令表暂存，调度线程随后经
// RkgHwqRunPagingTable → RkgPagingExecute 执行（hwq_exec.c）。开发板上强杀进程后，调度线程执行暂存的叶级更新时进程对象
// 还在、页表的 CPU 映射已撤，按记录里保存的 CPU 地址写蓝屏 0x50（RkgPgExecUpdate）。这里按同一次序走真实代码：记录路径
// 生成更新 → 按暂存路径拷一份命令表 → VidMm 释放页表（解除映射并还页）或 DestroyProcess → RkgHwqRunPagingTable。
// 修法（paging.c 第 2 节）：记录生成时就把页表页锁住（IoAllocateMdl + MmProbeAndLockPages），记录尾带页表 PA 与锁令牌；
// 执行时按令牌查旁表、经锁住的 MDL 建的系统映射写；令牌查不到（重复执行 / 重提交的副本）或保存的 CPU 地址已不映射那
// 一页（VidMm 撤表）时作废、一项不写。因此这些用例的判据是旁表的三个计数（Dev->PgPtLocked / PgPtUnlocked / PgPtInFlight）
// 与驱动留下的日志文案，而不是"经已还的页写入"由 ASan 报 use-after-poison：页被锁着，VidMm 的归还只记待释放（kshim 的
// MmFreePagesFromMdl），页的宿主内存留到最后一个 MmUnlockPages —— 这正是要用计数与 kshim_mem_outstanding 核对的那条链。
// 表还在时照常写入（对照组）。输入取开发板日志：叶级 idx 59、va 0x1163b000、物理页 0x51e2cb000 起
// （rk3588gpu-kernel.log.3 的 pg upd#82117）。
#define BOARD_PT_IDX   59u
#define BOARD_PT_VA    0x1163b000ull
#define BOARD_PT_PFN   0x51e2cbull
#define BOARD_PT_N     3u
#define BOARD_SYS_FENCE 4295044271ull      // 系统上下文进度栅栏（开发板日志 4295044270 的下一笔）
#define PG_PRIV_BYTES  1024u
#define PG_DMA_BYTES   64u
#define PG_COPY_TAG    'QgpT'

typedef struct {
  PVOID Copy;       // 暂存的命令表副本（sched_int.h 的 RKG_JOB_X.SysPrivCopy）
  ULONG PrivBytes;  // 记录占用的私有数据字节数
  ULONG DmaBytes;   // DMA 令牌字节数（记录条数 × 8）
} PG_QUEUED;

// BuildPagingBuffer 的记录路径（有 DMA 缓冲与私有数据，私有数据区给 PrivSize 字节），写出的命令表按暂存路径拷进
// 非分页池。a->MultipassOffset 由调用方带进来、驱动带出去：缓冲写不下（INSUFFICIENT）之后原样再调一次就是 VidMm 的
// "换一份缓冲续写"。
#define PG_PRIV_MAX    9216u              // 一张表 512 项的一条记录（64 + 512 × 16 + 16 = 8272 字节）放得下
static NTSTATUS PgQueueSized(PGPU_DEVICE Dev, DXGKARG_BUILDPAGINGBUFFER *a, PG_QUEUED *Q, ULONG PrivSize)
{
  ULONG64 priv[PG_PRIV_MAX / sizeof(ULONG64)];
  ULONG64 dma[PG_DMA_BYTES / sizeof(ULONG64)];
  if (PrivSize > sizeof priv) kshim_fail("STUB", "test: %lu bytes of private data exceed the %lu byte test buffer", PrivSize, (ULONG)sizeof priv);
  RtlZeroMemory(priv, sizeof priv);
  RtlZeroMemory(dma, sizeof dma);
  a->pDmaBuffer = dma;
  a->DmaSize = sizeof dma;
  a->pDmaBufferPrivateData = priv;
  a->DmaBufferPrivateDataSize = PrivSize;
  NTSTATUS st = RkgDxgkBuildPagingBuffer(Dev, a);
  Q->PrivBytes = (ULONG)(PrivSize - a->DmaBufferPrivateDataSize);
  Q->DmaBytes = (ULONG)(sizeof dma - a->DmaSize);
  Q->Copy = ExAllocatePool2(POOL_FLAG_NON_PAGED, Q->PrivBytes ? Q->PrivBytes : 8u, PG_COPY_TAG);
  if (!Q->Copy) kshim_fail("STUB", "test: no pool for the staged command table");
  RtlCopyMemory(Q->Copy, priv, Q->PrivBytes);
  a->pDmaBuffer = NULL;                    // 栈上的缓冲出了本函数即失效
  a->pDmaBufferPrivateData = NULL;
  return st;
}

static NTSTATUS PgQueue(PGPU_DEVICE Dev, DXGKARG_BUILDPAGINGBUFFER *a, PG_QUEUED *Q) { return PgQueueSized(Dev, a, Q, PG_PRIV_BYTES); }

// 叶级 UPDATE：BOARD_PT_N 项有效 PTE 写到 T 的第 BOARD_PT_IDX 项起，项指向 BasePa 起的 BOARD_PT_N 页。
static NTSTATUS PgQueueLeafUpdatePa(PGPU_DEVICE Dev, PRKG_PROCESS P, VM_PT *T, PG_QUEUED *Q, ULONG64 BasePa)
{
  DXGKARG_BUILDPAGINGBUFFER a;
  DXGK_PTE pte[BOARD_PT_N];
  RtlZeroMemory(&a, sizeof a);
  RtlZeroMemory(pte, sizeof pte);
  for (ULONG i = 0; i < BOARD_PT_N; i++) {
    pte[i].Valid = 1;
    pte[i].PageAddress = (BasePa >> PAGE_SHIFT) + i;
  }
  a.Operation = DXGK_OPERATION_UPDATE_PAGE_TABLE;
  a.UpdatePageTable.PageTableLevel = 0;
  a.UpdatePageTable.PageTableAddress.CpuVirtual = (PVOID)T->Va;
  a.UpdatePageTable.hProcess = (HANDLE)P;
  a.UpdatePageTable.UpdateMode = DXGK_PAGETABLEUPDATE_CPU_VIRTUAL;
  a.UpdatePageTable.pPageTableEntries = pte;
  a.UpdatePageTable.StartIndex = BOARD_PT_IDX;
  a.UpdatePageTable.NumPageTableEntries = BOARD_PT_N;
  a.UpdatePageTable.FirstPteVirtualAddress = BOARD_PT_VA;
  return PgQueue(Dev, &a, Q);
}

// 开发板原值：叶级项指向 BOARD_PT_PFN 起的几页（不归本驱动）。
static NTSTATUS PgQueueLeafUpdate(PGPU_DEVICE Dev, PRKG_PROCESS P, VM_PT *T, PG_QUEUED *Q)
{
  return PgQueueLeafUpdatePa(Dev, P, T, Q, (ULONG64)BOARD_PT_PFN << PAGE_SHIFT);
}

// 调度线程那一步：持 PagingLock 执行暂存的命令表（副本由调用方放掉）
static ULONG PgRunStaged(PGPU_DEVICE Dev, PVOID Copy, ULONG PrivBytes, ULONG DmaBytes)
{
  RkgLockAcquire(&Dev->PagingLock);
  ULONG done = RkgHwqRunPagingTable(Dev, Copy, PrivBytes, DmaBytes, BOARD_SYS_FENCE);
  RkgLockRelease(&Dev->PagingLock);
  return done;
}

// 执行暂存的命令表，然后放掉副本（作业释放时的做法）
static ULONG PgRunQueued(PGPU_DEVICE Dev, PG_QUEUED *Q)
{
  ULONG done = PgRunStaged(Dev, Q->Copy, Q->PrivBytes, Q->DmaBytes);
  ExFreePoolWithTag(Q->Copy, PG_COPY_TAG);
  Q->Copy = NULL;
  return done;
}

// 再拷一份暂存的命令表：系统把同一份命令表再交一次（重提交）时，同一条记录会被执行第二遍
static PVOID PgStagedCopy(PG_QUEUED *Q)
{
  PVOID c = ExAllocatePool2(POOL_FLAG_NON_PAGED, Q->PrivBytes ? Q->PrivBytes : 8u, PG_COPY_TAG);
  if (!c) kshim_fail("STUB", "test: no pool for a second copy of the staged command table");
  RtlCopyMemory(c, Q->Copy, Q->PrivBytes);
  return c;
}

// 旁表的三个计数（rk3588gpu.h：测试直接读）：已锁、已解锁、在途 = 已锁 − 已解锁
static LONG64 PgLocked(PGPU_DEVICE Dev) { return Dev->PgPtLocked; }
static LONG64 PgUnlocked(PGPU_DEVICE Dev) { return Dev->PgPtUnlocked; }
static LONG64 PgInFlight(PGPU_DEVICE Dev) { return Dev->PgPtInFlight; }

// 设备停止/卸载的兜底核对（paging.c 的 RkgPagingPtLocksDrain）写的那一行。不用 "still locked"：作废记录自己的日志里也有
// "the page itself is still locked"，那是修法的现场说明，不是残留。
#define PG_DRAIN_LINE "page table page(s) still locked"

// 用例收尾：设备上不留锁（在途为零、已锁 = 已解锁），拆设备之后日志里不能出现兜底核对的那一行
static VOID PgCaseEnd(PGPU_DEVICE Dev, const char *Name)
{
  KCHECK(PgInFlight(Dev) == 0 && PgLocked(Dev) == PgUnlocked(Dev),
    "%s: no page table lock left on the device (locked %lld, unlocked %lld, in flight %lld; want in flight 0 and locked = "
    "unlocked)", Name, PgLocked(Dev), PgUnlocked(Dev), PgInFlight(Dev));
  ULONG mark = KmdLogMark();
  KmdDevRemove(Dev);
  KCHECK(KmdLogFind(mark, PG_DRAIN_LINE) == NULL,
    "%s: removing the device writes no '%s' line (every record ended its page table lock)", Name, PG_DRAIN_LINE);
}

// 内核日志限频（KMD-DIAG-KLOG，rk3588gpu.h 的 GpuLogSampled）：系统上下文分页命令表的执行结果行（hwq_exec.c 的
// RkgHwqRunPagingTable）正常执行时只在首次与每 1024 次写一行、行尾带 run #n；执行数不等于记录数的反常照常每次写。
// 计数器是驱动里的文件级 static，在本进程里一直累加。本用例一口气执行 2049 次，必须登记在 main 的最后：排在前面会改掉
// 后面各用例那次执行的累计数（pg-vapa-fallback-close 那次落在哪个数上，决定它的执行行写不写）。
static VOID TestKlogSysRunSampled(VOID)
{
  KmdCaseBegin("klog-sys-run-sampled");
  PGPU_DEVICE Dev = MemDevAdd();

  // 1. 正常执行 2048 次：0 条记录，Done == N == 0。任意连续 2048 个累计数里恰有 2 个 1024 的倍数；只有本进程从没执行过
  //    分页命令表时才多出 #1 那一行
  ULONG mark = KmdLogMark();
  ULONG done = 0;
  for (ULONG i = 0; i < 2048u; i++) {
    done += PgRunStaged(Dev, NULL, 0, 0);
  }
  ULONG lines = KmdLogCount(mark, "paging record(s) executed on the CPU");
  KCHECK(done == 0u && (lines == 2u || lines == 3u) && KmdLogFind(mark, "; run #") != NULL,
    "2048 normal runs of an empty paging table: %lu record(s) executed (want 0), %lu executed line(s) (want 2, or 3 when the "
    "first run of the process is among them: first and every 1024th only), 'run #' tail %s", done, lines,
    KmdLogFind(mark, "; run #") ? "present" : "missing");

  // 2. 反常照写：1 条记录、私有数据 0 字节，记录头放不下（E 行 runs past the private data），Done 0 != N 1
  ULONG mark2 = KmdLogMark();
  done = PgRunStaged(Dev, NULL, 0, 8u);
  KCHECK(done == 0u && KmdLogCount(mark2, "0/1 paging record(s) executed") == 1u &&
         KmdLogFind(mark2, "runs past the private data") != NULL,
    "a paging table whose record does not fit: %lu record(s) executed (want 0), '0/1 paging record(s) executed' line(s) %lu "
    "(want 1: an anomaly is written every time), 'runs past the private data' line %s", done,
    KmdLogCount(mark2, "0/1 paging record(s) executed"), KmdLogFind(mark2, "runs past the private data") ? "present" : "missing");

  PgCaseEnd(Dev, "klog-sys-run-sampled");
  KmdCaseEnd();
}

// 9.1 页表还在：记录路径锁住这一页，执行时经锁住的映射照常写入（对照组，证明测试走到了执行）
static VOID TestQueuedUpdatePtLive(VOID)
{
  KmdCaseBegin("pg-queued-update-pt-live");
  PGPU_DEVICE Dev = MemDevAdd();
  PRKG_PROCESS P = ProcCreate(Dev, (HANDLE)(ULONG_PTR)0x5100);
  VM_PT t;
  PG_QUEUED q;
  PtAlloc(&t);
  ULONG64 ptPa = (ULONG64)MmGetPhysicalAddress((PVOID)t.Va).QuadPart;
  LONG64 locked0 = PgLocked(Dev);
  LONG64 unlocked0 = PgUnlocked(Dev);
  NTSTATUS st = PgQueueLeafUpdate(Dev, P, &t, &q);
  KCHECK(st == STATUS_SUCCESS && q.DmaBytes == 8u && q.PrivBytes != 0 && t.Va[BOARD_PT_IDX] == 0,
    "record path: BuildPagingBuffer 0x%08lx, %lu DMA token byte(s) (want 8 = one record), %lu private byte(s); entry %u not "
    "written at build time (0x%llx)", st, q.DmaBytes, q.PrivBytes, BOARD_PT_IDX, t.Va[BOARD_PT_IDX]);
  KCHECK(PgLocked(Dev) == locked0 + 1 && PgInFlight(Dev) == 1,
    "record path locks the page table page: locked %lld -> %lld (want +1), in flight %lld (want 1)", locked0, PgLocked(Dev),
    PgInFlight(Dev));
  LONG written = RkgDiagReadPg(Dev, RKG_PGC_PTE_WRITTEN);
  LONG bad = RkgDiagReadPg(Dev, RKG_PGC_BAD);
  LONG dc = RkgDiagReadPg(Dev, RKG_PGC_DC_CLEAN);
  ULONG dcCalls = kshim_mem_dc_clean_calls();
  ULONG mis = kshim_mem_cache_mismatch();
  ULONG mark = KmdLogMark();
  LONG exec0 = RkgDiagReadPg(Dev, RKG_PGC_EXECUTED);
  ULONG done = PgRunQueued(Dev, &q);
  BOOLEAN ok = TRUE;
  for (ULONG i = 0; i < BOARD_PT_N; i++) {
    if ((t.Va[BOARD_PT_IDX + i] & MCUPT_PA_MASK) != ((BOARD_PT_PFN + i) << 12)) ok = FALSE;
  }
  // 记录路径经新映射：写前清理一次、写后清理一次（dc_clean +2）。kshim 记下最后一次 KeInvalidateRangeAllCaches 那一刻
  // VA 换算到的物理地址（按 VA 的缓存维护作用在这个物理地址上），必须是表页 PA + idx × 8、长度 n × 8。第二份映射请求的
  // 缓存类型与表页分配时的类型（写合并）相同。
  PVOID cva = NULL;
  ULONG cbytes = 0;
  ULONG64 cpa = kshim_mem_dc_clean_last(&cva, &cbytes);
  KCHECK(RkgDiagReadPg(Dev, RKG_PGC_DC_CLEAN) == dc + 2 && kshim_mem_dc_clean_calls() == dcCalls + 2 &&
         cpa == ptPa + BOARD_PT_IDX * sizeof(ULONG64) && cbytes == BOARD_PT_N * sizeof(ULONG64),
    "the record cleans the entries before and after writing them: dc_clean +%ld (want 2), %lu KeInvalidateRangeAllCaches call(s) "
    "(want 2), the last at pa 0x%llx + %lu bytes (want 0x%llx + %lu)", RkgDiagReadPg(Dev, RKG_PGC_DC_CLEAN) - dc,
    kshim_mem_dc_clean_calls() - dcCalls, cpa, cbytes, ptPa + BOARD_PT_IDX * sizeof(ULONG64), (ULONG)(BOARD_PT_N * sizeof(ULONG64)));
  KCHECK(kshim_mem_cache_mismatch() == mis,
    "the record's mapping of the locked table page asks for the page's own cache type (write-combined): %lu mismatching "
    "request(s) (want 0)", kshim_mem_cache_mismatch() - mis);
  KCHECK(done == 1u && ok && RkgDiagReadPg(Dev, RKG_PGC_PTE_WRITTEN) == written + (LONG)BOARD_PT_N,
    "queued leaf update, page table alive: %lu record(s) executed, entries %u..%u = 0x%llx 0x%llx 0x%llx (want pa 0x%llx.. in "
    "the descriptors), pte_written +%ld", done, BOARD_PT_IDX, BOARD_PT_IDX + BOARD_PT_N - 1, t.Va[BOARD_PT_IDX],
    t.Va[BOARD_PT_IDX + 1], t.Va[BOARD_PT_IDX + 2], BOARD_PT_PFN << 12, RkgDiagReadPg(Dev, RKG_PGC_PTE_WRITTEN) - written);
  KCHECK(PgInFlight(Dev) == 0 && PgUnlocked(Dev) == unlocked0 + 1 && RkgDiagReadPg(Dev, RKG_PGC_BAD) == bad,
    "execution ends the lock: unlocked %lld -> %lld (want +1), in flight %lld (want 0), bad +%ld (want 0)", unlocked0,
    PgUnlocked(Dev), PgInFlight(Dev), RkgDiagReadPg(Dev, RKG_PGC_BAD) - bad);
  // 执行结果那一行限频（hwq_exec.c 的 RkgHwqRunPagingTable，KMD-DIAG-KLOG）：改读 executed 计数的增量，不靠逐次写的行
  KCHECK(KmdLogFind(mark, "dropped") == NULL && RkgDiagReadPg(Dev, RKG_PGC_EXECUTED) == exec0 + 1,
    "no 'dropped' line; the record was executed once: executed +%ld (want 1)", RkgDiagReadPg(Dev, RKG_PGC_EXECUTED) - exec0);
  RkgDxgkDestroyProcess(Dev, (HANDLE)P);
  PtFree(&t);
  PgCaseEnd(Dev, "pg-queued-update-pt-live");
  KmdCaseEnd();
}

// 9.2 记录排队 → VidMm 释放页表（进程对象还在，开发板蓝屏现场）→ 执行：页仍被锁着、保存的地址已不映射，作废、一项不写
static VOID TestQueuedUpdatePtReleased(VOID)
{
  KmdCaseBegin("pg-queued-update-pt-released");
  PGPU_DEVICE Dev = MemDevAdd();
  PRKG_PROCESS P = ProcCreate(Dev, (HANDLE)(ULONG_PTR)0x5200);
  VM_PT t;
  PG_QUEUED q;
  ULONG out0 = kshim_mem_outstanding();
  PtAlloc(&t);
  PVOID oldVa = (PVOID)t.Va;
  NTSTATUS st = PgQueueLeafUpdate(Dev, P, &t, &q);
  KCHECK(st == STATUS_SUCCESS && q.DmaBytes == 8u, "record path: BuildPagingBuffer 0x%08lx, %lu DMA token byte(s)", st, q.DmaBytes);
  KCHECK(PgInFlight(Dev) == 1 && PgLocked(Dev) == 1, "record path: locked %lld, in flight %lld (want 1 and 1)", PgLocked(Dev),
    PgInFlight(Dev));
  ULONG outQueued = kshim_mem_outstanding();
  PtFree(&t);                              // VidMm 撤表：解除映射、还页；页被驱动锁着，归还只记待释放
  KCHECK(PgInFlight(Dev) == 1 && MmGetPhysicalAddress(oldVa).QuadPart == 0 && kshim_mem_outstanding() == outQueued - 1,
    "after VidMm freed the page table at %p the page is still locked: in flight %lld (want 1), the saved address maps nothing "
    "(pa 0x%llx, want 0), only the MDL went back (%lu block(s) outstanding, want %lu)", oldVa, PgInFlight(Dev),
    (ULONG64)MmGetPhysicalAddress(oldVa).QuadPart, kshim_mem_outstanding(), outQueued - 1);
  LONG written = RkgDiagReadPg(Dev, RKG_PGC_PTE_WRITTEN);
  LONG bad = RkgDiagReadPg(Dev, RKG_PGC_BAD);
  ULONG mark = KmdLogMark();
  ULONG done = PgRunQueued(Dev, &q);
  KCHECK(done == 1u && RkgDiagReadPg(Dev, RKG_PGC_PTE_WRITTEN) == written && RkgDiagReadPg(Dev, RKG_PGC_BAD) == bad + 1,
    "queued leaf update after the page table at %p was released: %lu record(s) walked, pte_written +%ld (want 0), bad +%ld "
    "(want 1)", oldVa, done, RkgDiagReadPg(Dev, RKG_PGC_PTE_WRITTEN) - written, RkgDiagReadPg(Dev, RKG_PGC_BAD) - bad);
  KCHECK(KmdLogFind(mark, "pg update #") != NULL && KmdLogFind(mark, "dropped: page table") != NULL &&
         KmdLogFind(mark, "the page itself is still locked") != NULL && KmdLogFind(mark, "nothing written") != NULL,
    "the drop is logged ('pg update #n dropped: page table ... (the page itself is still locked), nothing written')");
  KCHECK(PgInFlight(Dev) == 0 && PgUnlocked(Dev) == 1 && kshim_mem_outstanding() == out0,
    "execution ended the lock: unlocked %lld (want 1), in flight %lld (want 0); the held page went back with the last unlock "
    "(%lu block(s) outstanding, want the %lu from before the page table was allocated)", PgUnlocked(Dev), PgInFlight(Dev),
    kshim_mem_outstanding(), out0);
  RkgDxgkDestroyProcess(Dev, (HANDLE)P);
  PgCaseEnd(Dev, "pg-queued-update-pt-released");
  KmdCaseEnd();
}

// 9.3 记录排队 → DestroyProcess（表还没还）→ 执行：不解引用已释放的进程对象，记录作废，表不动
static VOID TestQueuedUpdateProcessDestroyed(VOID)
{
  KmdCaseBegin("pg-queued-update-process-destroyed");
  PGPU_DEVICE Dev = MemDevAdd();
  PRKG_PROCESS P = ProcCreate(Dev, (HANDLE)(ULONG_PTR)0x5300);
  VM_PT t;
  PG_QUEUED q;
  PtAlloc(&t);
  LONG64 locked0 = PgLocked(Dev);
  LONG64 unlocked0 = PgUnlocked(Dev);
  NTSTATUS st = PgQueueLeafUpdate(Dev, P, &t, &q);
  KCHECK(st == STATUS_SUCCESS && q.DmaBytes == 8u, "record path: BuildPagingBuffer 0x%08lx, %lu DMA token byte(s)", st, q.DmaBytes);
  KCHECK(PgLocked(Dev) == locked0 + 1 && PgInFlight(Dev) == 1,
    "record path locks the page table page: locked +%lld (want +1), in flight %lld (want 1)", PgLocked(Dev) - locked0,
    PgInFlight(Dev));
  RkgDxgkDestroyProcess(Dev, (HANDLE)P);   // 进程对象随最后一个 VM 引用释放
  KCHECK(PgInFlight(Dev) == 1,
    "DestroyProcess does not end the record's lock: in flight %lld (want 1; the record still owns the page)", PgInFlight(Dev));
  LONG gone = RkgDiagReadPg(Dev, RKG_PGC_PROC_GONE);
  LONG written = RkgDiagReadPg(Dev, RKG_PGC_PTE_WRITTEN);
  LONG bad = RkgDiagReadPg(Dev, RKG_PGC_BAD);
  ULONG mark = KmdLogMark();
  ULONG done = PgRunQueued(Dev, &q);
  KCHECK(done == 1u && t.Va[BOARD_PT_IDX] == 0 && t.Va[BOARD_PT_IDX + 1] == 0 && RkgDiagReadPg(Dev, RKG_PGC_PROC_GONE) == gone + 1,
    "queued leaf update of a destroyed process: %lu record(s) walked, entry %u = 0x%llx (want 0, not written), proc_gone +%ld",
    done, BOARD_PT_IDX, t.Va[BOARD_PT_IDX], RkgDiagReadPg(Dev, RKG_PGC_PROC_GONE) - gone);
  KCHECK(RkgDiagReadPg(Dev, RKG_PGC_PTE_WRITTEN) == written && RkgDiagReadPg(Dev, RKG_PGC_BAD) == bad,
    "nothing written: pte_written +%ld, bad +%ld (want 0 and 0)", RkgDiagReadPg(Dev, RKG_PGC_PTE_WRITTEN) - written,
    RkgDiagReadPg(Dev, RKG_PGC_BAD) - bad);
  KCHECK(KmdLogFind(mark, "is gone") != NULL && KmdLogFind(mark, "queued record dropped") != NULL,
    "the drop is logged ('process ... is gone ...; queued record dropped')");
  KCHECK(PgInFlight(Dev) == 0 && PgUnlocked(Dev) == unlocked0 + 1,
    "the void record ended the lock: unlocked +%lld (want +1), in flight %lld (want 0)", PgUnlocked(Dev) - unlocked0,
    PgInFlight(Dev));
  PtFree(&t);
  PgCaseEnd(Dev, "pg-queued-update-process-destroyed");
  KmdCaseEnd();
}

// 9.4 COPY_PAGE_TABLE_ENTRIES 的记录同理：两张表都在时照拷；目的表已撤时作废
static NTSTATUS PgQueueCopy(PGPU_DEVICE Dev, VM_PT *Src, VM_PT *Dst, PG_QUEUED *Q)
{
  DXGKARG_BUILDPAGINGBUFFER a;
  DXGK_BUILDPAGINGBUFFER_COPY_RANGE r;
  RtlZeroMemory(&a, sizeof a);
  RtlZeroMemory(&r, sizeof r);
  r.NumPageTableEntries = 2;
  r.SrcPageTableAddress = (D3DGPU_VIRTUAL_ADDRESS)(ULONG_PTR)Src->Va;
  r.DstPageTableAddress = (D3DGPU_VIRTUAL_ADDRESS)(ULONG_PTR)Dst->Va;
  r.SrcStartPteIndex = 4;
  r.DstStartPteIndex = 8;
  a.Operation = DXGK_OPERATION_COPY_PAGE_TABLE_ENTRIES;
  a.CopyPageTableEntries.NumRanges = 1;
  a.CopyPageTableEntries.pRanges = &r;
  return PgQueue(Dev, &a, Q);
}

static VOID TestQueuedCopyPtReleased(VOID)
{
  KmdCaseBegin("pg-queued-copy-pt-released");
  PGPU_DEVICE Dev = MemDevAdd();
  VM_PT s, d;
  PG_QUEUED q;
  PtAlloc(&s);
  PtAlloc(&d);
  s.Va[4] = 0x51e2cb403ull;
  s.Va[5] = 0x51e2cc403ull;
  NTSTATUS st = PgQueueCopy(Dev, &s, &d, &q);
  ULONG done = PgRunQueued(Dev, &q);
  KCHECK(st == STATUS_SUCCESS && q.DmaBytes == 8u && done == 1u && d.Va[8] == s.Va[4] && d.Va[9] == s.Va[5],
    "queued copy, both tables alive: BuildPagingBuffer 0x%08lx, %lu token byte(s), %lu executed, dst[8..9] = 0x%llx 0x%llx "
    "(want 0x%llx 0x%llx)", st, q.DmaBytes, done, d.Va[8], d.Va[9], s.Va[4], s.Va[5]);
  KCHECK(PgLocked(Dev) == 2 && PgUnlocked(Dev) == 2 && PgInFlight(Dev) == 0,
    "the copy record locks both tables and the execution ends both: locked %lld, unlocked %lld (want 2 and 2), in flight %lld "
    "(want 0)", PgLocked(Dev), PgUnlocked(Dev), PgInFlight(Dev));
  d.Va[8] = 0;
  d.Va[9] = 0;
  st = PgQueueCopy(Dev, &s, &d, &q);
  KCHECK(st == STATUS_SUCCESS && PgLocked(Dev) == 4 && PgInFlight(Dev) == 2,
    "second copy record: BuildPagingBuffer 0x%08lx, locked %lld (want 4), in flight %lld (want 2: destination and source)", st,
    PgLocked(Dev), PgInFlight(Dev));
  PtFree(&d);                              // 目的表在执行之前被撤（页被这条记录锁着，归还只记待释放）
  LONG bad = RkgDiagReadPg(Dev, RKG_PGC_BAD);
  LONG written = RkgDiagReadPg(Dev, RKG_PGC_PTE_WRITTEN);
  ULONG mark = KmdLogMark();
  done = PgRunQueued(Dev, &q);
  KCHECK(done == 1u && RkgDiagReadPg(Dev, RKG_PGC_BAD) == bad + 1 && RkgDiagReadPg(Dev, RKG_PGC_PTE_WRITTEN) == written,
    "queued copy after the destination table was released: %lu walked, pte_written +%ld (want 0), bad +%ld (want 1)", done,
    RkgDiagReadPg(Dev, RKG_PGC_PTE_WRITTEN) - written, RkgDiagReadPg(Dev, RKG_PGC_BAD) - bad);
  KCHECK(KmdLogFind(mark, "pg copy (destination) #") != NULL && KmdLogFind(mark, "dropped: page table") != NULL &&
         KmdLogFind(mark, "the page itself is still locked") != NULL && KmdLogFind(mark, "nothing written") != NULL,
    "the drop is logged ('pg copy (destination) #n dropped: page table ... (the page itself is still locked), nothing written')");
  KCHECK(PgInFlight(Dev) == 0 && PgUnlocked(Dev) == 4 && s.Va[4] == 0x51e2cb403ull && s.Va[5] == 0x51e2cc403ull,
    "both locks of the void record ended: unlocked %lld (want 4), in flight %lld (want 0); the source table is untouched "
    "(0x%llx 0x%llx)", PgUnlocked(Dev), PgInFlight(Dev), s.Va[4], s.Va[5]);
  PtFree(&s);
  PgCaseEnd(Dev, "pg-queued-copy-pt-released");
  KmdCaseEnd();
}

// 9.5 锁页之后 VidMm 撤表：执行作废、一项不写；页的宿主内存留到锁结束（kshim 里 VidMm 的归还只记待释放），之后才真正释放
static VOID TestQueuedUpdatePtHeldUntilUnlock(VOID)
{
  KmdCaseBegin("pg-queued-update-pt-held-until-unlock");
  PGPU_DEVICE Dev = MemDevAdd();
  PRKG_PROCESS P = ProcCreate(Dev, (HANDLE)(ULONG_PTR)0x5400);
  VM_PT t;
  PG_QUEUED q;
  ULONG out0 = kshim_mem_outstanding();
  PtAlloc(&t);
  PVOID oldVa = (PVOID)t.Va;
  ULONG64 oldPa = (ULONG64)MmGetPhysicalAddress(oldVa).QuadPart;
  NTSTATUS st = PgQueueLeafUpdate(Dev, P, &t, &q);
  KCHECK(st == STATUS_SUCCESS && q.DmaBytes == 8u && PgLocked(Dev) == 1 && PgInFlight(Dev) == 1,
    "record path: status 0x%08lx, %lu token byte(s), locked %lld (want 1), in flight %lld (want 1)", st, q.DmaBytes, PgLocked(Dev),
    PgInFlight(Dev));
  ULONG outQueued = kshim_mem_outstanding();   // 页表页、它的 MDL、旁表项、暂存副本
  PtFree(&t);                                  // VidMm 撤表：解除映射、还页（页被锁着，只记待释放）
  KCHECK(kshim_mem_outstanding() == outQueued - 1 && MmGetPhysicalAddress(oldVa).QuadPart == 0,
    "VidMm returned the page table while the record holds it: %lu block(s) outstanding (want %lu: the MDL went back, the locked "
    "page stayed), the saved address maps nothing (pa 0x%llx, was 0x%llx)", kshim_mem_outstanding(), outQueued - 1,
    (ULONG64)MmGetPhysicalAddress(oldVa).QuadPart, oldPa);
  LONG written = RkgDiagReadPg(Dev, RKG_PGC_PTE_WRITTEN);
  LONG bad = RkgDiagReadPg(Dev, RKG_PGC_BAD);
  ULONG mark = KmdLogMark();
  ULONG done = PgRunQueued(Dev, &q);
  KCHECK(done == 1u && RkgDiagReadPg(Dev, RKG_PGC_PTE_WRITTEN) == written && RkgDiagReadPg(Dev, RKG_PGC_BAD) == bad + 1,
    "the record runs against a table VidMm already took back: %lu walked, pte_written +%ld (want 0), bad +%ld (want 1)", done,
    RkgDiagReadPg(Dev, RKG_PGC_PTE_WRITTEN) - written, RkgDiagReadPg(Dev, RKG_PGC_BAD) - bad);
  KCHECK(KmdLogFind(mark, "pg update #") != NULL && KmdLogFind(mark, "dropped: page table") != NULL &&
         KmdLogFind(mark, "the page itself is still locked") != NULL && KmdLogFind(mark, "nothing written") != NULL,
    "logged as a drop with the reason ('the page itself is still locked'), nothing written");
  KCHECK(PgInFlight(Dev) == 0 && kshim_mem_outstanding() == out0,
    "ending the lock released the page: in flight %lld (want 0), %lu block(s) outstanding (want %lu, the count from before the "
    "page table was allocated)", PgInFlight(Dev), kshim_mem_outstanding(), out0);
  RkgDxgkDestroyProcess(Dev, (HANDLE)P);
  PgCaseEnd(Dev, "pg-queued-update-pt-held-until-unlock");
  KmdCaseEnd();
}

// 9.6 记录还没执行就被丢弃（复位 / TDR 的拆除路径）：RkgPagingDropRecords 按令牌结束锁；再丢一次是无操作（幂等）
static VOID TestQueuedDropRecords(VOID)
{
  KmdCaseBegin("pg-queued-drop-records");
  PGPU_DEVICE Dev = MemDevAdd();
  PRKG_PROCESS P = ProcCreate(Dev, (HANDLE)(ULONG_PTR)0x5500);
  VM_PT t;
  PG_QUEUED q;
  PtAlloc(&t);
  NTSTATUS st = PgQueueLeafUpdate(Dev, P, &t, &q);
  KCHECK(st == STATUS_SUCCESS && q.DmaBytes == 8u && PgLocked(Dev) == 1 && PgInFlight(Dev) == 1,
    "record path: status 0x%08lx, %lu token byte(s), locked %lld (want 1), in flight %lld (want 1)", st, q.DmaBytes, PgLocked(Dev),
    PgInFlight(Dev));
  ULONG mark = KmdLogMark();
  ULONG scanned = RkgPagingDropRecords(Dev, q.Copy, q.PrivBytes, q.DmaBytes);   // submit.c 的作业释放 / 队列拆除
  KCHECK(scanned == 1u && PgUnlocked(Dev) == 1 && PgInFlight(Dev) == 0 && PgLocked(Dev) == PgUnlocked(Dev),
    "dropping the staged command table: %lu record(s) scanned (want 1), locked %lld / unlocked %lld (want 1 / 1), in flight "
    "%lld (want 0)", scanned, PgLocked(Dev), PgUnlocked(Dev), PgInFlight(Dev));
  KCHECK(KmdLogFind(mark, "pg drop: 1 locked page table(s) ended without their record being executed") != NULL,
    "the drop is logged ('pg drop: 1 locked page table(s) ended without their record being executed')");
  KCHECK(MmGetPhysicalAddress((PVOID)t.Va).QuadPart != 0 && t.Va[BOARD_PT_IDX] == 0,
    "the page itself is untouched: VidMm still maps it (pa 0x%llx) and entry %u is still 0x%llx",
    (ULONG64)MmGetPhysicalAddress((PVOID)t.Va).QuadPart, BOARD_PT_IDX, t.Va[BOARD_PT_IDX]);
  // 幂等：再丢一次（系统重提交、两条丢弃路径先后到达）不重复解锁、不再记一行、不崩
  mark = KmdLogMark();
  LONG64 unlocked1 = PgUnlocked(Dev);
  scanned = RkgPagingDropRecords(Dev, q.Copy, q.PrivBytes, q.DmaBytes);
  KCHECK(scanned == 1u && PgUnlocked(Dev) == unlocked1 && PgInFlight(Dev) == 0 && KmdLogCount(mark, "pg drop:") == 0,
    "a second drop is a no-op: %lu record(s) scanned (want 1), unlocked %lld -> %lld (no second unlock), in flight %lld (want 0), "
    "no 'pg drop' line", scanned, unlocked1, PgUnlocked(Dev), PgInFlight(Dev));
  ExFreePoolWithTag(q.Copy, PG_COPY_TAG);
  q.Copy = NULL;
  RkgDxgkDestroyProcess(Dev, (HANDLE)P);
  PtFree(&t);
  PgCaseEnd(Dev, "pg-queued-drop-records");
  KmdCaseEnd();
}

// 9.7 同一条记录被执行两遍（系统重提交的副本）：第二次查不到令牌 → 作废、一项不写、计数不重复减
static VOID TestQueuedUpdateDuplicate(VOID)
{
  KmdCaseBegin("pg-queued-update-duplicate");
  PGPU_DEVICE Dev = MemDevAdd();
  PRKG_PROCESS P = ProcCreate(Dev, (HANDLE)(ULONG_PTR)0x5600);
  VM_PT t;
  PG_QUEUED q;
  PtAlloc(&t);
  NTSTATUS st = PgQueueLeafUpdate(Dev, P, &t, &q);
  KCHECK(st == STATUS_SUCCESS && q.DmaBytes == 8u && PgLocked(Dev) == 1 && PgInFlight(Dev) == 1,
    "record path: status 0x%08lx, %lu token byte(s), locked %lld (want 1), in flight %lld (want 1)", st, q.DmaBytes, PgLocked(Dev),
    PgInFlight(Dev));
  PVOID dup = PgStagedCopy(&q);            // 系统按同一份命令表再交一次
  LONG written = RkgDiagReadPg(Dev, RKG_PGC_PTE_WRITTEN);
  ULONG done = PgRunQueued(Dev, &q);
  ULONG64 first = t.Va[BOARD_PT_IDX];
  LONG64 unlocked1 = PgUnlocked(Dev);
  KCHECK(done == 1u && RkgDiagReadPg(Dev, RKG_PGC_PTE_WRITTEN) == written + (LONG)BOARD_PT_N && PgInFlight(Dev) == 0,
    "first run: %lu record(s) executed, pte_written +%ld (want +%lu), in flight %lld (want 0)", done,
    RkgDiagReadPg(Dev, RKG_PGC_PTE_WRITTEN) - written, BOARD_PT_N, PgInFlight(Dev));
  LONG bad = RkgDiagReadPg(Dev, RKG_PGC_BAD);
  ULONG mark = KmdLogMark();
  done = PgRunStaged(Dev, dup, q.PrivBytes, q.DmaBytes);   // 第二份副本：同一条令牌，已经结束
  ExFreePoolWithTag(dup, PG_COPY_TAG);
  KCHECK(done == 1u && RkgDiagReadPg(Dev, RKG_PGC_PTE_WRITTEN) == written + (LONG)BOARD_PT_N &&
         RkgDiagReadPg(Dev, RKG_PGC_BAD) == bad && t.Va[BOARD_PT_IDX] == first,
    "the duplicate: %lu record(s) walked, pte_written +%ld (still +%lu, want no more), bad +%ld (want 0), entry %u = 0x%llx "
    "(unchanged)", done, RkgDiagReadPg(Dev, RKG_PGC_PTE_WRITTEN) - written, BOARD_PT_N,
    RkgDiagReadPg(Dev, RKG_PGC_BAD) - bad, BOARD_PT_IDX, t.Va[BOARD_PT_IDX]);
  KCHECK(KmdLogFind(mark, "dropped: lock token") != NULL && KmdLogFind(mark, "is already finished (duplicate record") != NULL &&
         KmdLogFind(mark, "nothing written") != NULL,
    "the duplicate is logged ('pg update dropped: lock token n is already finished (duplicate record ...), nothing written')");
  KCHECK(PgUnlocked(Dev) == unlocked1 && PgInFlight(Dev) == 0 && PgLocked(Dev) == unlocked1,
    "the duplicate unlocks nothing again: locked %lld / unlocked %lld (want %lld / %lld), in flight %lld (want 0)", PgLocked(Dev),
    PgUnlocked(Dev), unlocked1, unlocked1, PgInFlight(Dev));
  RkgDxgkDestroyProcess(Dev, (HANDLE)P);
  PtFree(&t);
  PgCaseEnd(Dev, "pg-queued-update-duplicate");
  KmdCaseEnd();
}

// 9.8 一次 UPDATE 拆成两份缓冲（开发板上回归的现场）：第一份写出一块之后写不下，BuildPagingBuffer 返回
// INSUFFICIENT，VidMm 照常提交这一份，再按 MultipassOffset 换一份缓冲续写第二块，两份都执行。防的缺陷：写不下时把已写进
// 第一份的那条记录的锁也结束，第一块执行时报 "already finished" 被作废，level-2 表第 0 项没写，[0, 1 GiB) 整段不可达。
// 输入取开发板日志（klog-tdr-0041.txt 的 pg upd#29 与随后的 "level 2 idx 0 n 284"）：level 2、idx 0、n 512、InitialUpdate，
// pte[0] 指向 level-1 表 pa 0x156e37000，拆成 284 + 228。另把接缝两侧（283、284）与末项（511）写成有效（开发板上这些项
// 无效；加上它们是为了核对第二块从 pPageTableEntries[284] 取数）。执行前整张表填哨兵，没被写到的项会留着哨兵。
// 两块都按 HWS 的次序走：两份缓冲先后暂存，之后调度线程依次执行。
#define BOARD_MP_LEVEL  2u
#define BOARD_MP_N      512u
#define BOARD_MP_FIRST  284u
#define BOARD_MP_L1_PFN 0x156e37ull
#define PG_MP_SENTINEL  0x5e5e5e5e5e5e5e5eull
#define PG_MP_PRIV1     (RKG_PAGING_REC_HDR_BYTES + RKG_PG_TAIL_UPDATE_BYTES + BOARD_MP_FIRST * (ULONG)sizeof(DXGK_PTE))
static DXGK_PTE g_MpPte[BOARD_MP_N];

static ULONG64 PgMpWant(ULONG i)
{
  return g_MpPte[i].Valid ? (MCUPT_DESC_TABLE | (((ULONG64)g_MpPte[i].PageAddress << 12) & MCUPT_PA_MASK)) : 0ull;
}

// [First, First + N) 全部等于 PgMpWant（Want = TRUE）或全部还是哨兵（Want = FALSE）；不符时 *Bad 给第一个不符的下标
static BOOLEAN PgMpRange(VM_PT *T, ULONG First, ULONG N, BOOLEAN Want, PULONG Bad)
{
  for (ULONG i = First; i < First + N; i++) {
    if (T->Va[i] != (Want ? PgMpWant(i) : PG_MP_SENTINEL)) {
      *Bad = i;
      return FALSE;
    }
  }
  *Bad = MAXULONG;
  return TRUE;
}

// TLB 失效的观测：kshim 没有 GPU 寄存器模型，AS 命令发不出去。把这个 VM 摆成"占着 AS 1、GPU 可能仍在运行"（HwOn = 1、
// HwState = BROKEN → vmgate.h 的 RKG_VMHW_STALE）：RkgVmFlushRange 不碰寄存器、报 Flushed，RkgPgAsFlush 计 as_flush_fail
// 并写出 LOCK/UNLOCK 的范围——据此核对排队路径每一块都照旧发出了 TLB 失效、范围就是这一块。用完原样复原。
typedef struct { LONG AsId; BOOLEAN HwOn; ULONG HwState; } PG_AS_SAVE;
static VOID PgAsStaleOn(PGPU_DEVICE Dev, PRKG_PROCESS P, PG_AS_SAVE *S)
{
  S->AsId = P->Vm->AsId;
  S->HwOn = Dev->HwOn;
  S->HwState = Dev->HwState;
  P->Vm->AsId = 1;
  Dev->HwOn = TRUE;
  Dev->HwState = RK3588GPU_HW_BROKEN;
}
static VOID PgAsStaleOff(PGPU_DEVICE Dev, PRKG_PROCESS P, const PG_AS_SAVE *S)
{
  P->Vm->AsId = S->AsId;
  Dev->HwOn = S->HwOn;
  Dev->HwState = S->HwState;
}

// 执行一份暂存的缓冲，核对它那一块 [First, First + N)：写对、此后的项仍是哨兵、pte_written / as_flush_fail 按一块计、
// dc_clean 计两次（写前、写后）且最后一次落在这一块（表页 PA + First × 8，长度 N × 8）、TLB 失效的范围就是这一块
static VOID PgMpRunChunk(PGPU_DEVICE Dev, PG_QUEUED *Q, VM_PT *T, ULONG64 PtPa, ULONG First, ULONG N, const char *Which)
{
  LONG written = RkgDiagReadPg(Dev, RKG_PGC_PTE_WRITTEN);
  LONG dc = RkgDiagReadPg(Dev, RKG_PGC_DC_CLEAN);
  LONG asf = RkgDiagReadPg(Dev, RKG_PGC_AS_FLUSH_FAIL);
  LONG bad = RkgDiagReadPg(Dev, RKG_PGC_BAD);
  ULONG dcCalls = kshim_mem_dc_clean_calls();
  ULONG mark = KmdLogMark();
  ULONG done = PgRunQueued(Dev, Q);
  ULONG badIdx = MAXULONG;
  ULONG restIdx = MAXULONG;
  BOOLEAN ok = PgMpRange(T, First, N, TRUE, &badIdx);
  BOOLEAN rest = PgMpRange(T, First + N, BOARD_MP_N - First - N, FALSE, &restIdx);
  KCHECK(done == 1u && ok && rest && RkgDiagReadPg(Dev, RKG_PGC_PTE_WRITTEN) == written + (LONG)N && RkgDiagReadPg(Dev, RKG_PGC_BAD) == bad,
    "%s chunk [%lu, %lu): %lu record(s) executed (want 1), first wrong entry %ld (want -1; entry 0x%llx, want 0x%llx), first "
    "entry past the chunk that is no longer the sentinel %ld (want -1), pte_written +%ld (want %lu), bad +%ld (want 0)", Which,
    First, First + N, done, (LONG)badIdx, ok ? 0ull : T->Va[badIdx], ok ? 0ull : PgMpWant(badIdx), (LONG)restIdx,
    RkgDiagReadPg(Dev, RKG_PGC_PTE_WRITTEN) - written, N, RkgDiagReadPg(Dev, RKG_PGC_BAD) - bad);
  PVOID cva = NULL;
  ULONG cbytes = 0;
  ULONG64 cpa = kshim_mem_dc_clean_last(&cva, &cbytes);
  KCHECK(RkgDiagReadPg(Dev, RKG_PGC_DC_CLEAN) == dc + 2 && kshim_mem_dc_clean_calls() == dcCalls + 2 &&
         cpa == PtPa + (ULONG64)First * sizeof(ULONG64) && cbytes == N * (ULONG)sizeof(ULONG64),
    "%s chunk: cleaned before and after the write through the record's mapping, exactly this chunk: dc_clean +%ld (want 2), %lu "
    "KeInvalidateRangeAllCaches call(s) (want 2), the last at pa 0x%llx + %lu bytes (want 0x%llx + %lu)", Which,
    RkgDiagReadPg(Dev, RKG_PGC_DC_CLEAN) - dc, kshim_mem_dc_clean_calls() - dcCalls, cpa, cbytes,
    PtPa + (ULONG64)First * sizeof(ULONG64), N * (ULONG)sizeof(ULONG64));
  char range[64];
  sprintf_s(range, sizeof range, "AS1 LOCK/UNLOCK [%llx, +%llx)", (ULONG64)First << 30, (ULONG64)N << 30);
  KCHECK(RkgDiagReadPg(Dev, RKG_PGC_AS_FLUSH_FAIL) == asf + 1 && KmdLogFind(mark, range) != NULL,
    "%s chunk: the TLB invalidation is still issued for this chunk: as_flush_fail +%ld (want 1, the VM sits on AS 1 with the GPU "
    "marked possibly running), log has '%s'", Which, RkgDiagReadPg(Dev, RKG_PGC_AS_FLUSH_FAIL) - asf, range);
  KCHECK(KmdLogFind(mark, "already finished") == NULL && KmdLogFind(mark, "dropped") == NULL,
    "%s chunk: no 'already finished' / 'dropped' line (the chunk written into the buffer before INSUFFICIENT kept its lock)", Which);
}

static VOID TestQueuedUpdateMultipass(VOID)
{
  KmdCaseBegin("pg-queued-update-multipass");
  PGPU_DEVICE Dev = MemDevAdd();
  PRKG_PROCESS P = ProcCreate(Dev, (HANDLE)(ULONG_PTR)0x5700);
  VM_PT t;
  PG_QUEUED q1, q2;
  DXGKARG_BUILDPAGINGBUFFER a;
  ULONG badIdx;
  PtAlloc(&t);
  ULONG64 ptPa = (ULONG64)MmGetPhysicalAddress((PVOID)t.Va).QuadPart;
  for (ULONG i = 0; i < BOARD_MP_N; i++) t.Va[i] = PG_MP_SENTINEL;
  RtlZeroMemory(g_MpPte, sizeof g_MpPte);
  g_MpPte[0].Valid = 1;
  g_MpPte[0].PageAddress = BOARD_MP_L1_PFN;
  g_MpPte[BOARD_MP_FIRST - 1].Valid = 1;
  g_MpPte[BOARD_MP_FIRST - 1].PageAddress = BOARD_MP_L1_PFN + 1;
  g_MpPte[BOARD_MP_FIRST].Valid = 1;
  g_MpPte[BOARD_MP_FIRST].PageAddress = BOARD_MP_L1_PFN + 2;
  g_MpPte[BOARD_MP_N - 1].Valid = 1;
  g_MpPte[BOARD_MP_N - 1].PageAddress = BOARD_MP_L1_PFN + 3;
  RtlZeroMemory(&a, sizeof a);
  a.Operation = DXGK_OPERATION_UPDATE_PAGE_TABLE;
  a.UpdatePageTable.PageTableLevel = BOARD_MP_LEVEL;
  a.UpdatePageTable.PageTableAddress.CpuVirtual = (PVOID)t.Va;
  a.UpdatePageTable.hProcess = (HANDLE)P;
  a.UpdatePageTable.UpdateMode = DXGK_PAGETABLEUPDATE_CPU_VIRTUAL;
  a.UpdatePageTable.pPageTableEntries = g_MpPte;
  a.UpdatePageTable.StartIndex = 0;
  a.UpdatePageTable.NumPageTableEntries = BOARD_MP_N;
  a.UpdatePageTable.Flags.InitialUpdate = 1;
  a.UpdatePageTable.FirstPteVirtualAddress = 0;
  a.MultipassOffset = 0;
  ULONG mark = KmdLogMark();
  NTSTATUS st = PgQueueSized(Dev, &a, &q1, PG_MP_PRIV1);
  KCHECK(st == STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER && a.MultipassOffset == BOARD_MP_FIRST && q1.DmaBytes == 8u &&
         q1.PrivBytes == PG_MP_PRIV1,
    "first buffer (%lu private bytes): status 0x%08lx (want INSUFFICIENT_DMA_BUFFER 0x%08lx), MultipassOffset %lu (want %u), %lu "
    "token byte(s) (want 8 = the first chunk), %lu private byte(s) used (want %lu)", (ULONG)PG_MP_PRIV1, st,
    (ULONG)STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER, a.MultipassOffset, BOARD_MP_FIRST, q1.DmaBytes, q1.PrivBytes, (ULONG)PG_MP_PRIV1);
  KCHECK(PgLocked(Dev) == 1 && PgUnlocked(Dev) == 0 && PgInFlight(Dev) == 1 && KmdLogFind(mark, "pg drop:") == NULL,
    "the chunk already in the first buffer keeps its page table lock across the INSUFFICIENT return (VidMm submits that "
    "buffer): locked %lld / unlocked %lld / in flight %lld (want 1 / 0 / 1), no 'pg drop' line", PgLocked(Dev), PgUnlocked(Dev),
    PgInFlight(Dev));
  st = PgQueueSized(Dev, &a, &q2, PG_PRIV_MAX);
  KCHECK(st == STATUS_SUCCESS && a.MultipassOffset == 0 && q2.DmaBytes == 8u && PgLocked(Dev) == 2 && PgInFlight(Dev) == 2,
    "second buffer continues at entry %u: status 0x%08lx, MultipassOffset %lu afterwards (want 0), %lu token byte(s) (want 8), "
    "locked %lld / in flight %lld (want 2 / 2)", BOARD_MP_FIRST, st, a.MultipassOffset, q2.DmaBytes, PgLocked(Dev), PgInFlight(Dev));
  KCHECK(PgMpRange(&t, 0, BOARD_MP_N, FALSE, &badIdx),
    "nothing is written at build time (entry %ld is no longer the sentinel)", (LONG)badIdx);
  PG_AS_SAVE as;
  PgAsStaleOn(Dev, P, &as);
  ULONG mis = kshim_mem_cache_mismatch();
  PgMpRunChunk(Dev, &q1, &t, ptPa, 0, BOARD_MP_FIRST, "first");
  PgMpRunChunk(Dev, &q2, &t, ptPa, BOARD_MP_FIRST, BOARD_MP_N - BOARD_MP_FIRST, "second");
  PgAsStaleOff(Dev, P, &as);
  KCHECK(PgMpRange(&t, 0, BOARD_MP_N, TRUE, &badIdx),
    "all %u entries are written as given after both buffers ran (first wrong entry %ld)", BOARD_MP_N, (LONG)badIdx);
  KCHECK(t.Va[0] == (MCUPT_DESC_TABLE | (BOARD_MP_L1_PFN << 12)),
    "level-2 entry 0 points at the level-1 table pa 0x%llx (0x%llx): [0, 1 GiB) is reachable", BOARD_MP_L1_PFN << 12, t.Va[0]);
  KCHECK(PgInFlight(Dev) == 0 && PgLocked(Dev) == 2 && PgUnlocked(Dev) == 2 && kshim_mem_cache_mismatch() == mis &&
         KmdLogFind(mark, "already finished") == NULL,
    "both locks ended by the execution: locked %lld / unlocked %lld (want 2 / 2), in flight %lld (want 0); %lu mapping(s) asked for a "
    "cache type other than the page's (want 0); no 'already finished' line", PgLocked(Dev), PgUnlocked(Dev), PgInFlight(Dev),
    kshim_mem_cache_mismatch() - mis);
  RkgDxgkDestroyProcess(Dev, (HANDLE)P);
  PtFree(&t);
  PgCaseEnd(Dev, "pg-queued-update-multipass");
  KmdCaseEnd();
}

// 9.9 COPY 同理：两个 range，第一份缓冲只放得下一条（记录头 64 + 记录尾 32 字节），第二条换缓冲续写，两份都执行
static VOID TestQueuedCopyMultipass(VOID)
{
  KmdCaseBegin("pg-queued-copy-multipass");
  PGPU_DEVICE Dev = MemDevAdd();
  VM_PT s, d;
  PG_QUEUED q1, q2;
  DXGKARG_BUILDPAGINGBUFFER a;
  DXGK_BUILDPAGINGBUFFER_COPY_RANGE r[2];
  PtAlloc(&s);
  PtAlloc(&d);
  s.Va[4] = 0x51e2cb403ull;
  s.Va[5] = 0x51e2cc403ull;
  s.Va[20] = 0x51e2cd403ull;
  s.Va[21] = 0x51e2ce403ull;
  RtlZeroMemory(r, sizeof r);
  r[0].NumPageTableEntries = 2;
  r[0].SrcPageTableAddress = (D3DGPU_VIRTUAL_ADDRESS)(ULONG_PTR)s.Va;
  r[0].DstPageTableAddress = (D3DGPU_VIRTUAL_ADDRESS)(ULONG_PTR)d.Va;
  r[0].SrcStartPteIndex = 4;
  r[0].DstStartPteIndex = 8;
  r[1] = r[0];
  r[1].SrcStartPteIndex = 20;
  r[1].DstStartPteIndex = 40;
  RtlZeroMemory(&a, sizeof a);
  a.Operation = DXGK_OPERATION_COPY_PAGE_TABLE_ENTRIES;
  a.CopyPageTableEntries.NumRanges = 2;
  a.CopyPageTableEntries.pRanges = r;
  a.MultipassOffset = 0;
  ULONG mark = KmdLogMark();
  NTSTATUS st = PgQueueSized(Dev, &a, &q1, RKG_PAGING_REC_HDR_BYTES + RKG_PG_TAIL_COPY_BYTES);
  KCHECK(st == STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER && a.MultipassOffset == 1u && q1.DmaBytes == 8u,
    "first buffer: status 0x%08lx (want INSUFFICIENT_DMA_BUFFER), MultipassOffset %lu (want 1 = one range written), %lu token "
    "byte(s) (want 8)", st, a.MultipassOffset, q1.DmaBytes);
  KCHECK(PgInFlight(Dev) == 2 && PgLocked(Dev) == 4 && PgUnlocked(Dev) == 2 && KmdLogFind(mark, "pg drop:") == NULL,
    "range 0 is in the first buffer and keeps both locks; range 1 did not fit and only its two locks ended: locked %lld / unlocked "
    "%lld / in flight %lld (want 4 / 2 / 2), no 'pg drop' line", PgLocked(Dev), PgUnlocked(Dev), PgInFlight(Dev));
  st = PgQueueSized(Dev, &a, &q2, PG_PRIV_BYTES);
  KCHECK(st == STATUS_SUCCESS && a.MultipassOffset == 0 && q2.DmaBytes == 8u && PgInFlight(Dev) == 4,
    "second buffer continues at range 1: status 0x%08lx, MultipassOffset %lu afterwards (want 0), %lu token byte(s) (want 8), in "
    "flight %lld (want 4)", st, a.MultipassOffset, q2.DmaBytes, PgInFlight(Dev));
  ULONG64 dPa = (ULONG64)MmGetPhysicalAddress((PVOID)d.Va).QuadPart;
  LONG dc = RkgDiagReadPg(Dev, RKG_PGC_DC_CLEAN);
  ULONG dcCalls = kshim_mem_dc_clean_calls();
  ULONG done1 = PgRunQueued(Dev, &q1);
  KCHECK(done1 == 1u && d.Va[8] == s.Va[4] && d.Va[9] == s.Va[5] && d.Va[40] == 0 && d.Va[41] == 0,
    "first buffer: %lu record(s) executed, dst[8..9] = 0x%llx 0x%llx (want 0x%llx 0x%llx), dst[40..41] = 0x%llx 0x%llx (still 0)",
    done1, d.Va[8], d.Va[9], s.Va[4], s.Va[5], d.Va[40], d.Va[41]);
  ULONG cbytes = 0;
  ULONG64 cpa = kshim_mem_dc_clean_last(NULL, &cbytes);
  KCHECK(RkgDiagReadPg(Dev, RKG_PGC_DC_CLEAN) == dc + 3 && kshim_mem_dc_clean_calls() == dcCalls + 3 && cpa == dPa + 8 * sizeof(ULONG64) &&
         cbytes == 2 * sizeof(ULONG64),
    "the copy record cleans the source and destination ranges before copying and the destination after: dc_clean +%ld (want 3), "
    "the last at pa 0x%llx + %lu bytes (want 0x%llx + 16)", RkgDiagReadPg(Dev, RKG_PGC_DC_CLEAN) - dc, cpa, cbytes, dPa + 8 * sizeof(ULONG64));
  ULONG done2 = PgRunQueued(Dev, &q2);
  KCHECK(done2 == 1u && d.Va[40] == s.Va[20] && d.Va[41] == s.Va[21],
    "second buffer: %lu record(s) executed, dst[40..41] = 0x%llx 0x%llx (want 0x%llx 0x%llx)", done2, d.Va[40], d.Va[41], s.Va[20],
    s.Va[21]);
  KCHECK(PgInFlight(Dev) == 0 && PgLocked(Dev) == 6 && PgUnlocked(Dev) == 6 && KmdLogFind(mark, "already finished") == NULL &&
         KmdLogFind(mark, "dropped") == NULL,
    "every lock ended exactly once: locked %lld / unlocked %lld (want 6 / 6), in flight %lld (want 0); no 'already finished' / "
    "'dropped' line", PgLocked(Dev), PgUnlocked(Dev), PgInFlight(Dev));
  PtFree(&d);
  PtFree(&s);
  PgCaseEnd(Dev, "pg-queued-copy-multipass");
  KmdCaseEnd();
}

// 9.10 开发板强杀现场的完整次序：记录排队 → DestroyProcess → VidMm 回收这张表（解除映射、还页）→ 系统队列执行。记录
// 持有的锁让表页在执行之前不被真正回收（kshim 里 VidMm 的归还只记待释放），执行时进程已不在 → 作废、一项不写；锁随之
// 结束，表页这时才真正释放。
static VOID TestQueuedUpdateProcessTeardown(VOID)
{
  KmdCaseBegin("pg-queued-update-process-teardown");
  PGPU_DEVICE Dev = MemDevAdd();
  ULONG out0 = kshim_mem_outstanding();
  PRKG_PROCESS P = ProcCreate(Dev, (HANDLE)(ULONG_PTR)0x5800);
  VM_PT t;
  PG_QUEUED q;
  PtAlloc(&t);
  PVOID oldVa = (PVOID)t.Va;
  NTSTATUS st = PgQueueLeafUpdate(Dev, P, &t, &q);
  KCHECK(st == STATUS_SUCCESS && q.DmaBytes == 8u && PgLocked(Dev) == 1 && PgInFlight(Dev) == 1,
    "record path: status 0x%08lx, %lu token byte(s), locked %lld (want 1), in flight %lld (want 1)", st, q.DmaBytes, PgLocked(Dev),
    PgInFlight(Dev));
  RkgDxgkDestroyProcess(Dev, (HANDLE)P);   // 进程被强杀：进程对象随最后一个 VM 引用释放
  ULONG outQueued = kshim_mem_outstanding();
  PtFree(&t);                              // VidMm 拆进程的页表：解除映射、还页（页被记录锁着，只记待释放）
  KCHECK(PgInFlight(Dev) == 1 && kshim_mem_outstanding() == outQueued - 1 && MmGetPhysicalAddress(oldVa).QuadPart == 0,
    "process destroyed and its page table returned by VidMm while the record holds it: in flight %lld (want 1), %lu block(s) "
    "outstanding (want %lu: only the MDL went back, the locked page stayed), the saved address maps nothing (pa 0x%llx)",
    PgInFlight(Dev), kshim_mem_outstanding(), outQueued - 1, (ULONG64)MmGetPhysicalAddress(oldVa).QuadPart);
  LONG gone = RkgDiagReadPg(Dev, RKG_PGC_PROC_GONE);
  LONG written = RkgDiagReadPg(Dev, RKG_PGC_PTE_WRITTEN);
  ULONG mark = KmdLogMark();
  ULONG done = PgRunQueued(Dev, &q);
  KCHECK(done == 1u && RkgDiagReadPg(Dev, RKG_PGC_PROC_GONE) == gone + 1 && RkgDiagReadPg(Dev, RKG_PGC_PTE_WRITTEN) == written &&
         KmdLogFind(mark, "queued record dropped") != NULL,
    "the system queue runs the record after the teardown: %lu walked, proc_gone +%ld (want 1), pte_written +%ld (want 0), "
    "logged as 'queued record dropped'", done, RkgDiagReadPg(Dev, RKG_PGC_PROC_GONE) - gone,
    RkgDiagReadPg(Dev, RKG_PGC_PTE_WRITTEN) - written);
  KCHECK(PgInFlight(Dev) == 0 && PgUnlocked(Dev) == 1 && kshim_mem_outstanding() == out0,
    "the record ended its lock and only now the table page is really freed: unlocked %lld (want 1), in flight %lld (want 0), %lu "
    "block(s) outstanding (want %lu, the count before the process was created)", PgUnlocked(Dev), PgInFlight(Dev),
    kshim_mem_outstanding(), out0);
  PgCaseEnd(Dev, "pg-queued-update-process-teardown");
  KmdCaseEnd();
}

// 9.11 一条记录既没执行也没被丢弃（令牌丢了）：移除设备时由缓冲批次判定结束 —— 停止时还开着的那一份按 'W' 记账
// （系统仍可能提交它），批次更早的按 'I' 记账（系统建了、从没提交，见 9.12）。设备拆掉之后不留锁、不留 MDL（kshim 在
// 用例收尾核对泄漏），VidMm 随后照常还页
static VOID TestQueuedLockDrainAtRemove(VOID)
{
  KmdCaseBegin("pg-queued-drain-at-remove");
  PGPU_DEVICE Dev = MemDevAdd();
  PRKG_PROCESS P = ProcCreate(Dev, (HANDLE)(ULONG_PTR)0x5900);
  VM_PT t;
  PG_QUEUED q;
  PtAlloc(&t);
  NTSTATUS st = PgQueueLeafUpdate(Dev, P, &t, &q);
  KCHECK(st == STATUS_SUCCESS && PgInFlight(Dev) == 1, "record path: status 0x%08lx, in flight %lld (want 1)", st, PgInFlight(Dev));
  ExFreePoolWithTag(q.Copy, PG_COPY_TAG);  // 缺陷模拟：命令表副本丢了，既没执行也没走丢弃路径
  q.Copy = NULL;
  RkgDxgkDestroyProcess(Dev, (HANDLE)P);
  LONG64 locked1 = PgLocked(Dev);           // 设备对象随 KmdDevRemove 释放：计数在拆之前取
  LONG64 unlocked1 = PgUnlocked(Dev);
  ULONG mark = KmdLogMark();
  KmdDevRemove(Dev);
  KCHECK(KmdLogFind(mark, "1 page table page(s) of the paging buffer still open at remove device (batch 1) ended as well") != NULL,
    "removing the device reports the lock of the buffer that was still open with its batch and ends it ('pg pt locks: 1 page "
    "table page(s) of the paging buffer still open at remove device (batch 1) ended as well ...')");
  KCHECK(locked1 == 1 && unlocked1 == 0,
    "the lock was still held when the device was removed: locked %lld (want 1), unlocked %lld (want 0)", locked1, unlocked1);
  KCHECK(KmdLogFind(mark, PG_DRAIN_LINE) == NULL,
    "no '%s' line: the record belonged to a paging buffer, so the backstop check is not reached", PG_DRAIN_LINE);
  PtFree(&t);                              // 锁已结束：VidMm 还页即真正释放
  KmdCaseEnd();
}

// 9.12 系统建了一份分页缓冲、之后没提交（开发板实测：每次设备停止都剩几百把锁，locked − unlocked = 288～570，而
// `records − executed` 恰好是它的两倍 —— 每份缓冲里一条更新、一条 FLUSH_TLB，更新那条带一把锁）。这种缓冲里的记录永远
// 不会执行，系统也没有回调告诉驱动，只能按缓冲的边界收：一份缓冲被下一份替换掉之后，批次号更早的锁在设备停止时按
// "系统建了、没提交" 结束。这里按同一次序走真实代码：第一份缓冲的记录留着不执行，第二份缓冲的记录执行完（它的锁随执行
// 结束），随后拆设备 —— 只剩第一份那一把，日志里出现 'I' 行、没有兜底核对的 'E' 行。
static VOID TestQueuedEndAbandonedBuffer(VOID)
{
  KmdCaseBegin("pg-queued-end-abandoned-buffer");
  PGPU_DEVICE Dev = MemDevAdd();
  PRKG_PROCESS P = ProcCreate(Dev, (HANDLE)(ULONG_PTR)0x5C00);
  VM_PT t1;
  VM_PT t2;
  PG_QUEUED q1;
  PG_QUEUED q2;
  PtAlloc(&t1);
  PtAlloc(&t2);
  NTSTATUS st1 = PgQueueLeafUpdate(Dev, P, &t1, &q1);      // 第一份缓冲：系统建了它，之后没提交
  NTSTATUS st2 = PgQueueLeafUpdate(Dev, P, &t2, &q2);      // 第二份缓冲：换了一份私有数据，批次 +1
  KCHECK(st1 == STATUS_SUCCESS && st2 == STATUS_SUCCESS && q1.DmaBytes == 8u && q2.DmaBytes == 8u &&
         PgLocked(Dev) == 2 && PgInFlight(Dev) == 2,
    "two buffers: status 0x%08lx / 0x%08lx, %lu + %lu token byte(s), locked %lld (want 2), in flight %lld (want 2)", st1,
    st2, q1.DmaBytes, q2.DmaBytes, PgLocked(Dev), PgInFlight(Dev));
  ULONG done = PgRunQueued(Dev, &q2);                      // 第二份被执行：它那把锁在执行路径结束
  KCHECK(done == 1u && PgUnlocked(Dev) == 1 && PgInFlight(Dev) == 1,
    "the second buffer runs: %lu record(s) executed, unlocked %lld (want 1), in flight %lld (want 1: only the first buffer's "
    "page is left)", done, PgUnlocked(Dev), PgInFlight(Dev));
  ExFreePoolWithTag(q1.Copy, PG_COPY_TAG);                 // 第一份的命令表系统再也不会交来（也没有回调）
  q1.Copy = NULL;
  RkgDxgkDestroyProcess(Dev, (HANDLE)P);
  LONG64 locked1 = PgLocked(Dev);                          // 设备对象随 KmdDevRemove 释放：计数在拆之前取
  LONG64 unlocked1 = PgUnlocked(Dev);
  LONG64 inflight1 = PgInFlight(Dev);
  ULONG mark = KmdLogMark();
  KmdDevRemove(Dev);
  KCHECK(KmdLogFind(mark, "1 page table page(s) ended at remove device without their record being executed") != NULL &&
         KmdLogFind(mark, "never submitted them (buffer batch below 2") != NULL,
    "the page of the buffer the OS never submitted is ended and reported with its batch ('pg pt locks: 1 page table page(s) "
    "ended at remove device without their record being executed: the OS built the paging buffers holding those records and "
    "never submitted them (buffer batch below 2 ...)')");
  KCHECK(KmdLogFind(mark, PG_DRAIN_LINE) == NULL,
    "no '%s' line: the abandoned buffer is ended before the backstop check, which stays for locks with no buffer at all",
    PG_DRAIN_LINE);
  KCHECK(locked1 == 2 && unlocked1 == 1 && inflight1 == 1,
    "before the device was removed only the abandoned buffer's page was held: locked %lld (want 2), unlocked %lld (want 1), in "
    "flight %lld (want 1)", locked1, unlocked1, inflight1);
  PtFree(&t1);                             // 锁已结束：VidMm 还页即真正释放
  PtFree(&t2);
  KmdCaseEnd();
}

// 9.13 按记录的每种结束方式数锁：每种方式恰好结束一条记录占的那一把锁，方式之间不重复解锁，没有漏掉的结束路径。
// 开发板上每次停止剩下的那几百把锁来自"系统建了缓冲、没提交"（9.12 收尾走这一条），其余三种是原有的路径。
static VOID TestQueuedEndModes(VOID)
{
  KmdCaseBegin("pg-queued-end-modes");
  PGPU_DEVICE Dev = MemDevAdd();
  PRKG_PROCESS P = ProcCreate(Dev, (HANDLE)(ULONG_PTR)0x5D00);
  VM_PT t;
  PG_QUEUED q;
  PtAlloc(&t);
  LONG64 unlocked0 = PgUnlocked(Dev);

  // (a) 执行完：记录路径的锁由执行路径结束
  NTSTATUS st = PgQueueLeafUpdate(Dev, P, &t, &q);
  ULONG done = PgRunQueued(Dev, &q);
  KCHECK(st == STATUS_SUCCESS && done == 1u && PgUnlocked(Dev) == unlocked0 + 1 && PgInFlight(Dev) == 0,
    "(a) executed: status 0x%08lx, %lu record(s) executed, unlocked +%lld (want +1), in flight %lld (want 0)", st, done,
    PgUnlocked(Dev) - unlocked0, PgInFlight(Dev));
  unlocked0 = PgUnlocked(Dev);

  // (b) 生成时写不下：记录没写进缓冲，只结束这一条锁（DMA 缓冲没有令牌空间）
  DXGKARG_BUILDPAGINGBUFFER a;
  DXGK_PTE pte[BOARD_PT_N];
  ULONG64 priv[PG_PRIV_MAX / sizeof(ULONG64)];
  ULONG64 dma[1];
  RtlZeroMemory(&a, sizeof a);
  RtlZeroMemory(pte, sizeof pte);
  RtlZeroMemory(priv, sizeof priv);
  for (ULONG i = 0; i < BOARD_PT_N; i++) {
    pte[i].Valid = 1;
    pte[i].PageAddress = BOARD_PT_PFN + i;
  }
  a.Operation = DXGK_OPERATION_UPDATE_PAGE_TABLE;
  a.UpdatePageTable.PageTableLevel = 0;
  a.UpdatePageTable.PageTableAddress.CpuVirtual = (PVOID)t.Va;
  a.UpdatePageTable.hProcess = (HANDLE)P;
  a.UpdatePageTable.UpdateMode = DXGK_PAGETABLEUPDATE_CPU_VIRTUAL;
  a.UpdatePageTable.pPageTableEntries = pte;
  a.UpdatePageTable.StartIndex = BOARD_PT_IDX;
  a.UpdatePageTable.NumPageTableEntries = BOARD_PT_N;
  a.UpdatePageTable.FirstPteVirtualAddress = BOARD_PT_VA;
  a.pDmaBuffer = dma;
  a.DmaSize = 0;                                         // 没有令牌空间：RkgPgEmit 返回 INSUFFICIENT_DMA_BUFFER
  a.pDmaBufferPrivateData = priv;
  a.DmaBufferPrivateDataSize = PG_PRIV_BYTES;
  LONG64 locked1 = PgLocked(Dev);
  st = RkgDxgkBuildPagingBuffer(Dev, &a);
  a.pDmaBuffer = NULL;
  a.pDmaBufferPrivateData = NULL;
  KCHECK(st == STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER && PgUnlocked(Dev) == unlocked0 + 1 && PgInFlight(Dev) == 0,
    "(b) the record does not fit: status 0x%08lx (want STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER), unlocked +%lld (want +1: the "
    "one record that was not written), in flight %lld (want 0)", st, PgUnlocked(Dev) - unlocked0, PgInFlight(Dev));
  KCHECK(PgLocked(Dev) == locked1 + 1, "(b) the page was locked first and ended at once: locked +%lld (want +1)",
    PgLocked(Dev) - locked1);
  unlocked0 = PgUnlocked(Dev);

  // (c) 丢弃路径：暂存的命令表被系统作废，RkgPagingDropRecords 按令牌结束
  st = PgQueueLeafUpdate(Dev, P, &t, &q);
  ULONG scanned = RkgPagingDropRecords(Dev, q.Copy, q.PrivBytes, q.DmaBytes);
  ExFreePoolWithTag(q.Copy, PG_COPY_TAG);
  q.Copy = NULL;
  KCHECK(st == STATUS_SUCCESS && scanned == 1u && PgUnlocked(Dev) == unlocked0 + 1 && PgInFlight(Dev) == 0,
    "(c) dropped: status 0x%08lx, %lu record(s) scanned, unlocked +%lld (want +1), in flight %lld (want 0)", st, scanned,
    PgUnlocked(Dev) - unlocked0, PgInFlight(Dev));
  unlocked0 = PgUnlocked(Dev);

  // (d) 缓冲被下一份替换、系统没提交：设备停止时按批次结束（9.12 的收尾走这里）
  st = PgQueueLeafUpdate(Dev, P, &t, &q);                 // 第一份缓冲，留着不执行
  KCHECK(st == STATUS_SUCCESS && PgInFlight(Dev) == 1, "(d) first buffer: status 0x%08lx, in flight %lld (want 1)", st,
    PgInFlight(Dev));
  ExFreePoolWithTag(q.Copy, PG_COPY_TAG);
  q.Copy = NULL;
  st = PgQueueLeafUpdate(Dev, P, &t, &q);                 // 下一份缓冲：批次 +1，上一条成为"系统没提交"的那一类
  KCHECK(st == STATUS_SUCCESS && PgInFlight(Dev) == 2, "(d) second buffer: status 0x%08lx, in flight %lld (want 2)", st,
    PgInFlight(Dev));
  (VOID)PgRunQueued(Dev, &q);                             // 第二份执行，它那把锁在执行路径结束
  RkgDxgkDestroyProcess(Dev, (HANDLE)P);
  KCHECK(PgInFlight(Dev) == 1 && PgUnlocked(Dev) == unlocked0 + 1, "(d) only the abandoned buffer's page is left: in flight "
    "%lld (want 1), unlocked +%lld (want +1: the second buffer ran, the first did not)", PgInFlight(Dev),
    PgUnlocked(Dev) - unlocked0);
  LONG64 lockedStop = PgLocked(Dev);                      // 设备对象随 KmdDevRemove 释放：计数在拆之前取
  ULONG mark = KmdLogMark();
  KmdDevRemove(Dev);
  KCHECK(KmdLogFind(mark, "1 page table page(s) ended at remove device without their record being executed") != NULL,
    "(d) the abandoned buffer is ended at stop and reported as such ('pg pt locks: 1 page table page(s) ended at remove device "
    "without their record being executed ...')");
  KCHECK(KmdLogFind(mark, PG_DRAIN_LINE) == NULL, "(d) no '%s' line: the ending path covered it", PG_DRAIN_LINE);
  KCHECK(lockedStop == 5,
    "(d) five locks over the four modes, each ended by exactly one of them: locked %lld (want 5: (a) 1, (b) 1, (c) 1, (d) 2)",
    lockedStop);
  PtFree(&t);
  KmdCaseEnd();
}

// ---- 10. 不属于本驱动的页：CohFlushOnMap 只选页计数，进度栅栏不建映射 -----------------------------------------------
// 这两处以前借 MDL_PAGES_LOCKED 建映射：要碰的页由 VidMm 或系统持有，执行时手里只有 PTE 里的物理地址，本驱动没有可以
// 锁住它们的地址（Driver Verifier 按 0xC4/0x85 判违例，死亡用例 mdl-map-unlocked 就是这条规则）。现在两处都不建 MDL、
// 不建映射：CohFlushOnMap 只数选中的页，进度栅栏只回拒绝原因。判据是 kshim 的 MDL 计数（记录路径只为页表页建一个）、
// 缓存维护的计数与两处留下的日志行。

// 10.1 开关打开：叶级记录照常写入，选中的目标页一个 MDL、一次映射都不建
static VOID TestCohFlushCountsOnly(VOID)
{
  KmdCaseBegin("pg-coh-count");
  PGPU_DEVICE Dev = MemDevAdd();
  PRKG_PROCESS P = ProcCreate(Dev, (HANDLE)(ULONG_PTR)0x5A00);
  VM_PT t;
  PG_QUEUED q;
  PtAlloc(&t);
  RkgEng(Dev)->CohFlushOnMap = 1;                    // 参数开关缺省 0（device.c），这里按上板切片那样打开
  ULONG mdl0 = kshim_mem_mdls();
  ULONG flush0 = kshim_mem_flush_calls();
  ULONG dcCalls = kshim_mem_dc_clean_calls();
  ULONG mis = kshim_mem_cache_mismatch();
  LONG written = RkgDiagReadPg(Dev, RKG_PGC_PTE_WRITTEN);
  ULONG mark = KmdLogMark();
  NTSTATUS st = PgQueueLeafUpdate(Dev, P, &t, &q);
  KCHECK(st == STATUS_SUCCESS && PgInFlight(Dev) == 1,
    "record path with CohFlushOnMap on: status 0x%08lx, in flight %lld (want 1: the page table page is locked)", st,
    PgInFlight(Dev));
  ULONG done = PgRunQueued(Dev, &q);
  BOOLEAN ok = TRUE;
  for (ULONG i = 0; i < BOARD_PT_N; i++) {
    if ((t.Va[BOARD_PT_IDX + i] & MCUPT_PA_MASK) != ((BOARD_PT_PFN + i) << 12)) ok = FALSE;
  }
  // 记录路径自己只为页表页建一个 MDL；选中的 BOARD_PT_N 个目标页一个也没建（以前按页数再建一个并借标志）
  KCHECK(kshim_mem_mdls() == mdl0 + 1,
    "the record builds one MDL for the page table page and none for the %u selected page(s): %lu MDL(s) built (want %lu)", BOARD_PT_N,
    kshim_mem_mdls() - mdl0, 1u);
  // 缓存维护仍然只有记录路径自己的写前、写后两次，目标页一次都没有
  KCHECK(kshim_mem_dc_clean_calls() == dcCalls + 2 && kshim_mem_cache_mismatch() == mis,
    "the selected pages get no cache maintenance: %lu KeInvalidateRangeAllCaches call(s) (want 2, both for the page table "
    "entries), %lu mismatching mapping request(s) (want 0)", kshim_mem_dc_clean_calls() - dcCalls,
    kshim_mem_cache_mismatch() - mis);
  KCHECK(done == 1u && ok && RkgDiagReadPg(Dev, RKG_PGC_PTE_WRITTEN) == written + (LONG)BOARD_PT_N,
    "the update is written as before: %lu record(s) executed, entries %u..%u = 0x%llx 0x%llx 0x%llx, pte_written +%ld", done,
    BOARD_PT_IDX, BOARD_PT_IDX + BOARD_PT_N - 1, t.Va[BOARD_PT_IDX], t.Va[BOARD_PT_IDX + 1], t.Va[BOARD_PT_IDX + 2],
    RkgDiagReadPg(Dev, RKG_PGC_PTE_WRITTEN) - written);
  // 每次驱动加载只写一次的首行：归本驱动所有的页做缓存写回，其余（只有物理地址的页）只计数
  KCHECK(KmdLogFind(mark, "pg: CohFlushOnMap on: the pages each leaf update maps are flushed when they belong to the driver") != NULL &&
         KmdLogFind(mark, "0xC4/0x85 rejects") != NULL,
    "the switch reports which selected pages it flushes and which it only counts (one line per driver load)");
  KCHECK(kshim_mem_flush_calls() == flush0,
    "the selected pages are not the driver's own: no cache write-back is made for them (%lu KeFlushIoBuffers call(s), want 0)",
    kshim_mem_flush_calls() - flush0);
  KCHECK(KmdLogFind(mark, "no MDL for") == NULL && KmdLogFind(mark, "no system mapping for") == NULL,
    "no MDL failure and no mapping failure line: neither step is attempted any more");
  RkgDxgkDestroyProcess(Dev, (HANDLE)P);
  PtFree(&t);
  PgCaseEnd(Dev, "pg-coh-count");
  KmdCaseEnd();
}

// 10.2 开关打开、选中的页归本驱动所有（自留区，paging.c 的 RkgPgOwn*）时真做缓存写回：一条 KeFlushIoBuffers
//   （块的那份已锁 MDL），仍然不为目标页建 MDL、不建映射，表照旧写对。
static VOID TestCohFlushFlushesOwn(VOID)
{
  KmdCaseBegin("pg-coh-own-flush");
  PGPU_DEVICE Dev = MemDevAdd();
  PRKG_PROCESS P = ProcCreate(Dev, (HANDLE)(ULONG_PTR)0x5C00);
  VM_PT t;
  PG_QUEUED q;
  PtAlloc(&t);
  RkgEng(Dev)->CohFlushOnMap = 1;
  NTSTATUS st = RkgPgOwnOpen(Dev, 1ull << 20);
  ULONG64 Pa = RkgPgOwnPagePa(Dev, 0);
  KCHECK(NT_SUCCESS(st) && Pa != 0ull, "the driver-managed block is up (status 0x%08lx, page 0 at 0x%llx)", st, Pa);
  ULONG mdl0 = kshim_mem_mdls();
  ULONG flush0 = kshim_mem_flush_calls();
  ULONG dc0 = kshim_mem_dc_clean_calls();
  st = PgQueueLeafUpdatePa(Dev, P, &t, &q, Pa);
  KCHECK(st == STATUS_SUCCESS && PgInFlight(Dev) == 1, "record path: status 0x%08lx, in flight %lld (want 1)", st, PgInFlight(Dev));
  ULONG done = PgRunQueued(Dev, &q);
  BOOLEAN ok = TRUE;
  for (ULONG i = 0; i < BOARD_PT_N; i++) {
    if ((t.Va[BOARD_PT_IDX + i] & MCUPT_PA_MASK) != (Pa + (ULONG64)i * PAGE_SIZE)) ok = FALSE;
  }
  KCHECK(done == 1u && ok, "the entries are written as before: %lu record(s), %u entries pointing at the block pages", done,
    BOARD_PT_N);
  KCHECK(kshim_mem_flush_calls() == flush0 + 1,
    "the driver-owned pages are really flushed: %lu KeFlushIoBuffers call(s) (want 1, on the block MDL)",
    kshim_mem_flush_calls() - flush0);
  // 目标页仍然不建 MDL、不做按 VA 的缓存维护：这份 MDL 与映射是整个块建立时的那一份
  KCHECK(kshim_mem_mdls() == mdl0 + 1 && kshim_mem_dc_clean_calls() == dc0 + 2,
    "no MDL and no per-page cache maintenance is added for the selected pages: %lu MDL(s) (want 1, the page table page), "
    "%lu KeInvalidateRangeAllCaches call(s) (want 2, both for the entries)", kshim_mem_mdls() - mdl0,
    kshim_mem_dc_clean_calls() - dc0);
  RkgPgOwnClose(Dev);
  RkgDxgkDestroyProcess(Dev, (HANDLE)P);
  PtFree(&t);
  PgCaseEnd(Dev, "pg-coh-own-flush");
  KmdCaseEnd();
}

// 10.2 进度栅栏：只有 GPU 地址时本驱动不建映射，回原因；对齐不合格单独报
static VOID TestFenceMapRefuses(VOID)
{
  KmdCaseBegin("pg-fence-refuse");
  PGPU_DEVICE Dev = MemDevAdd();
  PRKG_PROCESS P = ProcCreate(Dev, (HANDLE)(ULONG_PTR)0x5B00);
  PMDL Mdl = (PMDL)(ULONG_PTR)0x1;
  ULONG64 Pa = 0x1;
  PCSTR Why = NULL;
  ULONG mdl0 = kshim_mem_mdls();
  ULONG out0 = kshim_mem_outstanding();
  PVOID Va = RkgPagingFenceMap(P, BOARD_PT_VA, &Mdl, &Pa, &Why);
  KCHECK(Va == NULL && Mdl == NULL && Pa == 0 && Why != NULL,
    "progress fence with only a gpu va: no mapping (va %p, want NULL), no MDL (%p, want NULL), no page pa (%llx, want 0), a reason",
    Va, Mdl, Pa);
  KCHECK(Why != NULL && strstr(Why, "0xC4/0x85") != NULL && strstr(Why, "monitored fence") != NULL,
    "the reason names the owner of the page and the verifier rule the old borrowed mapping broke: '%s'", Why ? Why : "(null)");
  KCHECK(kshim_mem_mdls() == mdl0,
    "no MDL is built for the fence page: %lu MDL(s) (want 0)", kshim_mem_mdls() - mdl0);
  // 非 8 字节对齐的 GPU 地址（栅栏写走 64 位原子）单独报，与页的归属无关
  Mdl = (PMDL)(ULONG_PTR)0x1;
  Pa = 0x1;
  Why = NULL;
  Va = RkgPagingFenceMap(P, BOARD_PT_VA + 4u, &Mdl, &Pa, &Why);
  KCHECK(Va == NULL && Mdl == NULL && Pa == 0 && Why != NULL && strstr(Why, "not 8-byte aligned") != NULL,
    "a fence gpu va that is not 8-byte aligned is refused for its own reason: va %p (want NULL), '%s'", Va, Why ? Why : "(null)");
  RkgPagingFenceUnmap(NULL, NULL);                   // 没建过映射时收尾是空操作
  KCHECK(kshim_mem_mdls() == mdl0 && kshim_mem_outstanding() == out0,
    "releasing a mapping that was never built does nothing: %lu MDL(s), %lu block(s) outstanding (want the %lu from before "
    "the two calls)", kshim_mem_mdls() - mdl0, kshim_mem_outstanding(), out0);
  RkgDxgkDestroyProcess(Dev, (HANDLE)P);
  PgCaseEnd(Dev, "pg-fence-refuse");
  KmdCaseEnd();
}

// ---- 11. 内存与 MMU 外壳：寄存器、页表、计数与归属的状态断言 ----------------------------------------------------------
// 第 11 节直接查页表项、MMIO 寄存器、内存/进程计数、返回码与 kshim 的分配账，不以日志文本作为主要判据（日志只用来核对
// 静态函数写出的首行原因与 RkgPgLinkedCount 的计数）。static 函数无法从单独的测试翻译单元直接调用，经它们的公开入口
// 与可观察状态覆盖：RkgVmHwNote（RkgVmSetRoot 的硬件不可写回落）、RkgPgVaPa（记录路径锁页失败时的同页核对与回退）、
// RkgPgPtClose（排队记录执行完不留未解映射）、RkgPgLinkedCount（预留区改写/驱逐行里的 linked N/128 与 LinkedMask）、
// RkgAllocCount / RkgAllocAcctProcess / RkgAllocCallerProcess（Create/Open/Close/Destroy 的全局与进程计数）。

// 轨迹里第一次写 Pa 且值等于 Val 的序号（Mask 形式见 kshim_mmio_find_write）；没有时回 MAXULONG。
static ULONG MmioFindWriteVal(ULONG64 Pa, ULONG64 Val, ULONG From)
{
  ULONG n = kshim_mmio_trace_count();
  for (ULONG i = From; i < n; i++) {
    const KSHIM_MMIO_EVENT *e = kshim_mmio_trace_at(i);
    if (e->Write && e->Pa == Pa && e->Value == Val) return i;
  }
  return MAXULONG;
}

static ULONG MmioFindWrite(ULONG64 Pa, ULONG From)
{
  ULONG n = kshim_mmio_trace_count();
  for (ULONG i = From; i < n; i++) {
    const KSHIM_MMIO_EVENT *e = kshim_mmio_trace_at(i);
    if (e->Write && e->Pa == Pa) return i;
  }
  return MAXULONG;
}

static ULONG MmioFindRead(ULONG64 Pa, ULONG From)
{
  ULONG n = kshim_mmio_trace_count();
  for (ULONG i = From; i < n; i++) {
    const KSHIM_MMIO_EVENT *e = kshim_mmio_trace_at(i);
    if (!e->Write && e->Pa == Pa) return i;
  }
  return MAXULONG;
}

static ULONG MmioCountWriteVal(ULONG64 Pa, ULONG64 Val)
{
  ULONG n = kshim_mmio_trace_count();
  ULONG c = 0;
  for (ULONG i = 0; i < n; i++) {
    const KSHIM_MMIO_EVENT *e = kshim_mmio_trace_at(i);
    if (e->Write && e->Pa == Pa && e->Value == Val) c++;
  }
  return c;
}

static volatile UCHAR *GpuWinAdd(PGPU_DEVICE Dev)
{
  volatile UCHAR *w = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, NULL, NULL);
  Dev->Regs = w;
  Dev->RegsLen = GPU_MMIO_SIZE;
  return w;
}

static VOID GpuWinDrop(PGPU_DEVICE Dev)
{
  Dev->Regs = NULL;
  Dev->RegsLen = 0;
}

// GPU 寄存器窗口里某个 64 位寄存器（GpuWr64 先低后高）的最终值。
static BOOLEAN GpuRegIs32(ULONG Off, ULONG Want)
{
  return kshim_mmio_peek32(GPU_MMIO_PHYS + Off) == Want;
}

static BOOLEAN GpuRegIs64(ULONG Off, ULONG64 Want)
{
  return GpuRegIs32(Off, (ULONG)Want) && GpuRegIs32(Off + 4u, (ULONG)(Want >> 32));
}

static ULONG LinkedBitCount(const PRKG_PROCESS P)
{
  ULONG N = 0;
  for (ULONG i = 0; i < RKG_RESV_MASK_WORDS; i++) {
    ULONG W = (ULONG)P->LinkedMask[i];
    while (W != 0) {
      W &= W - 1u;
      N++;
    }
  }
  return N;
}

static VOID TestMemVmFlushCaches(VOID)
{
  KmdCaseBegin("mem-vm-flush-caches");
  PGPU_DEVICE Dev = MemDevAdd();
  (VOID)GpuWinAdd(Dev);
  const ULONG64 RawPa = GPU_MMIO_PHYS + GPU_INT_BASE + INT_RAWSTAT;
  const ULONG64 ClrPa = GPU_MMIO_PHYS + GPU_INT_BASE + INT_CLEAR;
  const ULONG64 CmdPa = GPU_MMIO_PHYS + GPU_CMD;

  // 1. GpuDevFlushCaches：清完成位 → 写 GPU_CMD = FLUSH_CLEAN_INV → 轮询 RAWSTAT 的完成位并清它
  kshim_mmio_poke32(RawPa, GPU_IRQ_CLEAN_CACHES_COMPLETED);
  kshim_mmio_trace_clear();
  NTSTATUS st = GpuDevFlushCaches(Dev, "memtest");
  ULONG Cmd = MmioFindWrite(CmdPa, 0);
  ULONG Clr = MmioFindWriteVal(ClrPa, GPU_IRQ_CLEAN_CACHES_COMPLETED, 0);
  ULONG Poll = MmioFindRead(RawPa, (Cmd != MAXULONG) ? Cmd : 0);
  KCHECK(st == STATUS_SUCCESS && Cmd != MAXULONG && kshim_mmio_trace_at(Cmd)->Value == GPU_FLUSH_CLEAN_INV &&
         kshim_mmio_peek32(CmdPa) == GPU_FLUSH_CLEAN_INV && Clr != MAXULONG && Clr < Cmd &&
         Poll != MAXULONG && !kshim_lock_held_by_current(&Dev->FlushLock),
    "GpuDevFlushCaches: status 0x%08lx (want 0), GPU_CMD write #%ld value 0x%llx (want 0x%x = GPU_FLUSH_CLEAN_INV), "
    "INT_CLEAR write #%ld before it (%u), RAWSTAT read #%ld after it (%u), GPU_CMD register 0x%x, FlushLock held %u (want 0)",
    st, (LONG)(Cmd == MAXULONG ? -1 : (LONG)Cmd), Cmd == MAXULONG ? 0ull : kshim_mmio_trace_at(Cmd)->Value,
    GPU_FLUSH_CLEAN_INV, (LONG)(Clr == MAXULONG ? -1 : (LONG)Clr), Clr < Cmd, (LONG)(Poll == MAXULONG ? -1 : (LONG)Poll),
    Poll != MAXULONG, kshim_mmio_peek32(CmdPa), kshim_lock_held_by_current(&Dev->FlushLock));

  // 2. GpuDevFlushCachesLocked：同一序列（调用者持 FlushLock 的入口）
  kshim_mmio_poke32(RawPa, GPU_IRQ_CLEAN_CACHES_COMPLETED);
  kshim_mmio_trace_clear();
  RkgLockAcquire(&Dev->FlushLock);                   // 入口的约定：调用方持 FlushLock
  st = GpuDevFlushCachesLocked(Dev);
  RkgLockRelease(&Dev->FlushLock);
  Cmd = MmioFindWrite(CmdPa, 0);
  Clr = MmioFindWriteVal(ClrPa, GPU_IRQ_CLEAN_CACHES_COMPLETED, 0);
  Poll = MmioFindRead(RawPa, (Cmd != MAXULONG) ? Cmd : 0);
  KCHECK(st == STATUS_SUCCESS && Cmd != MAXULONG && kshim_mmio_trace_at(Cmd)->Value == GPU_FLUSH_CLEAN_INV &&
         Clr != MAXULONG && Clr < Cmd && Poll != MAXULONG,
    "GpuDevFlushCachesLocked: status 0x%08lx (want 0), GPU_CMD write #%ld value 0x%llx (want 0x%x), INT_CLEAR write #%ld "
    "before it (%u), RAWSTAT read #%ld after it (%u)", st, (LONG)(Cmd == MAXULONG ? -1 : (LONG)Cmd),
    Cmd == MAXULONG ? 0ull : kshim_mmio_trace_at(Cmd)->Value, GPU_FLUSH_CLEAN_INV,
    (LONG)(Clr == MAXULONG ? -1 : (LONG)Clr), Clr < Cmd, (LONG)(Poll == MAXULONG ? -1 : (LONG)Poll), Poll != MAXULONG);

  // 3. 完成位始终不出现：100 ms 超时后 GpuDevFlushCaches 返回 STATUS_DEVICE_HARDWARE_ERROR，命令仍已写出
  kshim_mmio_poke32(RawPa, 0);
  kshim_mmio_trace_clear();
  ULONG64 t0 = kshim_clock_now();
  ULONG mark = KmdLogMark();
  st = GpuDevFlushCaches(Dev, "memtest-timeout");
  ULONG64 dt = kshim_clock_now() - t0;
  Cmd = MmioFindWrite(CmdPa, 0);
  KCHECK(st == STATUS_DEVICE_HARDWARE_ERROR && dt >= 1000000ull && Cmd != MAXULONG &&
         kshim_mmio_trace_at(Cmd)->Value == GPU_FLUSH_CLEAN_INV &&
         KmdLogFind(mark, "memtest-timeout: flush caches (GPU_CMD 00003304) TIMEOUT after 100 ms") != NULL,
    "flush timeout: status 0x%08lx (want STATUS_DEVICE_HARDWARE_ERROR), virtual time %llu us (want >= 100000 us), GPU_CMD "
    "write #%ld value 0x%llx (want 0x3304), timeout line logged", st, dt / 10ull,
    (LONG)(Cmd == MAXULONG ? -1 : (LONG)Cmd), Cmd == MAXULONG ? 0ull : kshim_mmio_trace_at(Cmd)->Value);

  GpuWinDrop(Dev);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

static VOID TestMemVmSetRoot(VOID)
{
  KmdCaseBegin("mem-vm-set-root");
  PGPU_DEVICE Dev = MemDevAdd();
  PRKG_ENGINE Eng = RkgEng(Dev);
  (VOID)GpuWinAdd(Dev);
  kshim_mmio_poke32(GPU_MMIO_PHYS + GPU_INT_BASE + INT_RAWSTAT, GPU_IRQ_CLEAN_CACHES_COMPLETED);
  Dev->HwOn = TRUE;
  Dev->HwState = RK3588GPU_HW_FW_RUNNING;
  Eng->State = RKGPU_ENGINE_READY;
  Eng->GpuInfo.as_present = (uint32_t)GPU_EXPECT_AS_PRESENT;

  PRKG_PROCESS P = ProcCreate(Dev, (HANDLE)(ULONG_PTR)0x6100);
  RKG_VM *Vm = P->Vm;
  const ULONG64 RootA = 0x0000001234500000ull;
  const ULONG64 RootB = 0x000000ABC0000000ull;
  const ULONG64 RootC = 0x0000005555000000ull;
  const ULONG64 RootD = 0x0000006666000000ull;
  const ULONG64 RootE = 0x0000007777000000ull;
  BOOLEAN upd = TRUE;

  // 1. 没有 AS 绑定时只记录根表，不访问硬件
  kshim_mmio_trace_clear();
  RkgVmSetRoot(Vm, RootA, 512, TRUE, &upd);
  KCHECK(upd == FALSE && Vm->RootPa == RootA && Vm->RootNumEntries == 512 && Vm->RootFromDdi == TRUE && Vm->AsId == -1 &&
         kshim_mmio_trace_count() == 0,
    "RkgVmSetRoot with no AS bound: AsUpdated %u (want 0), RootPa 0x%llx (want 0x%llx), entries %u (want 512), FromDdi %u "
    "(want 1), AsId %ld (want -1), %lu MMIO access(es) (want 0)", upd, Vm->RootPa, RootA, Vm->RootNumEntries,
    Vm->RootFromDdi, Vm->AsId, kshim_mmio_trace_count());

  // 2. 绑定 AS1：RkgVmActive 用 RootA 写 TRANSTAB/MEMATTR/TRANSCFG 与 UPDATE，并开中断位
  kshim_mmio_trace_clear();
  RkgHwGateShared(Eng);
  NTSTATUS st = RkgVmActive(Vm);
  RkgHwGateRelease(Eng);
  KCHECK(st == STATUS_SUCCESS && Vm->AsId == 1 && Vm->ActiveCnt == 1 && Eng->As[1].Vm == Vm && Eng->AsAllocMask == 0x3u &&
         Eng->UserAsUsed == 1 && GpuRegIs64(AS_TRANSTAB(1), RootA) && GpuRegIs64(AS_MEMATTR(1), MCUPT_MEMATTR) &&
         GpuRegIs64(AS_TRANSCFG(1), MCUPT_TRANSCFG) && GpuRegIs32(AS_COMMAND(1), AS_COMMAND_UPDATE) &&
         GpuRegIs32(MMU_INT_BASE + INT_CLEAR, 1u << 1) && Dev->Irq[RK3588GPU_IRQ_MMU].Info.Mask == (1u << 1) &&
         GpuRegIs32(MMU_INT_BASE + INT_MASK, 1u << 1),
    "RkgVmActive: status 0x%08lx, Vm AsId %ld (want 1), ActiveCnt %ld, As[1].Vm %p, AsAllocMask 0x%x (want 0x3), "
    "UserAsUsed %ld (want 1); TRANSTAB 0x%llx:0x%llx (want 0x%llx), MEMATTR 0x%llx:0x%llx, TRANSCFG 0x%llx:0x%llx, "
    "COMMAND 0x%x, INT_CLEAR 0x%x, MMU mask 0x%lx/0x%x (want bit 1)", st, Vm->AsId, Vm->ActiveCnt, Eng->As[1].Vm,
    Eng->AsAllocMask, Eng->UserAsUsed, kshim_mmio_peek32(GPU_MMIO_PHYS + AS_TRANSTAB(1) + 4u),
    kshim_mmio_peek32(GPU_MMIO_PHYS + AS_TRANSTAB(1)), RootA, kshim_mmio_peek32(GPU_MMIO_PHYS + AS_MEMATTR(1) + 4u),
    kshim_mmio_peek32(GPU_MMIO_PHYS + AS_MEMATTR(1)), kshim_mmio_peek32(GPU_MMIO_PHYS + AS_TRANSCFG(1) + 4u),
    kshim_mmio_peek32(GPU_MMIO_PHYS + AS_TRANSCFG(1)), kshim_mmio_peek32(GPU_MMIO_PHYS + AS_COMMAND(1)),
    kshim_mmio_peek32(GPU_MMIO_PHYS + MMU_INT_BASE + INT_CLEAR), Dev->Irq[RK3588GPU_IRQ_MMU].Info.Mask,
    kshim_mmio_peek32(GPU_MMIO_PHYS + MMU_INT_BASE + INT_MASK));

  // 3. 已占 AS1 时换根表：RkgVmSetRoot 写 TRANSTAB/MEMATTR/TRANSCFG（64 位先低后高）再 UPDATE（次序在 TRANSTAB 之后）
  kshim_mmio_trace_clear();
  upd = FALSE;
  RkgVmSetRoot(Vm, RootB, 512, TRUE, &upd);
  ULONG TrLo = MmioFindWriteVal(GPU_MMIO_PHYS + AS_TRANSTAB(1), (ULONG)RootB, 0);
  ULONG TrHi = MmioFindWriteVal(GPU_MMIO_PHYS + AS_TRANSTAB(1) + 4u, (ULONG)(RootB >> 32), 0);
  ULONG CmdUpd = MmioFindWriteVal(GPU_MMIO_PHYS + AS_COMMAND(1), AS_COMMAND_UPDATE, 0);
  ULONG ClrAs = MmioFindWriteVal(GPU_MMIO_PHYS + MMU_INT_BASE + INT_CLEAR, 1u << 1, 0);
  KCHECK(upd == TRUE && Vm->RootPa == RootB && Vm->RootNumEntries == 512 && Vm->RootFromDdi == TRUE &&
         GpuRegIs64(AS_TRANSTAB(1), RootB) && GpuRegIs64(AS_MEMATTR(1), MCUPT_MEMATTR) &&
         GpuRegIs64(AS_TRANSCFG(1), MCUPT_TRANSCFG) && GpuRegIs32(AS_COMMAND(1), AS_COMMAND_UPDATE) &&
         TrLo != MAXULONG && TrHi != MAXULONG && TrLo < TrHi && CmdUpd != MAXULONG && TrHi < CmdUpd && ClrAs != MAXULONG &&
         Dev->Irq[RK3588GPU_IRQ_MMU].Info.Mask == (1u << 1) &&
         kshim_mmio_check_order(GPU_MMIO_PHYS + AS_TRANSTAB(1), 0, GPU_MMIO_PHYS + AS_COMMAND(1), AS_COMMAND_UPDATE),
    "RkgVmSetRoot on AS1: AsUpdated %u (want 1), RootPa 0x%llx (want 0x%llx); TRANSTAB write #%ld low 0x%llx then #%ld high "
    "0x%llx then UPDATE #%ld, final TRANSTAB 0x%llx:0x%llx, MEMATTR 0x%llx:0x%llx, TRANSCFG 0x%llx:0x%llx, COMMAND 0x%x, "
    "INT_CLEAR write #%ld, MMU mask 0x%lx", upd, Vm->RootPa, RootB, (LONG)(TrLo == MAXULONG ? -1 : (LONG)TrLo),
    TrLo == MAXULONG ? 0ull : kshim_mmio_trace_at(TrLo)->Value, (LONG)(TrHi == MAXULONG ? -1 : (LONG)TrHi),
    TrHi == MAXULONG ? 0ull : kshim_mmio_trace_at(TrHi)->Value, (LONG)(CmdUpd == MAXULONG ? -1 : (LONG)CmdUpd),
    kshim_mmio_peek32(GPU_MMIO_PHYS + AS_TRANSTAB(1) + 4u), kshim_mmio_peek32(GPU_MMIO_PHYS + AS_TRANSTAB(1)),
    kshim_mmio_peek32(GPU_MMIO_PHYS + AS_MEMATTR(1) + 4u), kshim_mmio_peek32(GPU_MMIO_PHYS + AS_MEMATTR(1)),
    kshim_mmio_peek32(GPU_MMIO_PHYS + AS_TRANSCFG(1) + 4u), kshim_mmio_peek32(GPU_MMIO_PHYS + AS_TRANSCFG(1)),
    kshim_mmio_peek32(GPU_MMIO_PHYS + AS_COMMAND(1)), (LONG)(ClrAs == MAXULONG ? -1 : (LONG)ClrAs),
    Dev->Irq[RK3588GPU_IRQ_MMU].Info.Mask);

  // 4. DDI 根表已置：执行路径观察到的别的根表不覆盖、不写硬件
  kshim_mmio_trace_clear();
  upd = TRUE;
  RkgVmSetRoot(Vm, RootC, 512, FALSE, &upd);
  KCHECK(upd == FALSE && Vm->RootPa == RootB && kshim_mmio_trace_count() == 0,
    "RkgVmSetRoot(FromDdi = FALSE) after the DDI root: AsUpdated %u (want 0), RootPa 0x%llx (want the DDI root 0x%llx), "
    "%lu MMIO access(es) (want 0)", upd, Vm->RootPa, RootB, kshim_mmio_trace_count());

  // 5. RkgVmHwNote：GPU 可能仍在运行（TDR 步骤 3）：只记根表、不写硬件；首行写明快照字段，随后同一判定只计数不再写行
  Eng->Tdr.Active = 1;
  Eng->Tdr.Stage = 3;
  Eng->Tdr.Failed = 0;
  kshim_mmio_trace_clear();
  upd = TRUE;
  ULONG mark = KmdLogMark();
  RkgVmSetRoot(Vm, RootC, 512, TRUE, &upd);
  char want[320];
  sprintf_s(want, sizeof want,
    "vm: set root (vm %u, AS1, va 0 size 0) without hardware access: gpu may still run (Tdr.Active 1 stage 3 failed 0, engine 1, "
    "hw on 1 broken 0, AS enabled 1); the root is recorded only, the AS is enabled with it after the reset / engine stop; "
    "later occurrences of this reason are only counted", Vm->Id);
  KCHECK(upd == FALSE && Vm->RootPa == RootC && Vm->RootNumEntries == 512 && Vm->RootFromDdi == TRUE &&
         kshim_mmio_trace_count() == 0 && KmdLogFind(mark, want) != NULL,
    "RkgVmHwNote STALE (TDR active stage 3): AsUpdated %u (want 0), RootPa 0x%llx (want 0x%llx recorded), %lu MMIO access(es) "
    "(want 0), reason line '%s' %s", upd, Vm->RootPa, RootC, kshim_mmio_trace_count(), want,
    KmdLogFind(mark, want) ? "written" : "missing");

  mark = KmdLogMark();
  upd = TRUE;
  RkgVmSetRoot(Vm, RootD, 512, TRUE, &upd);
  KCHECK(upd == FALSE && Vm->RootPa == RootD && KmdLogFind(mark, "without hardware access") == NULL &&
         KmdLogFind(mark, "recorded from SetRootPageTable (AS1 bound") != NULL,
    "second STALE root record: AsUpdated %u (want 0), RootPa 0x%llx (want 0x%llx), a second reason line %s (want none: only "
    "counted), 'recorded from SetRootPageTable (AS1 bound' line %s", upd, Vm->RootPa, RootD,
    KmdLogFind(mark, "without hardware access") ? "written" : "not written",
    KmdLogFind(mark, "recorded from SetRootPageTable (AS1 bound") ? "written" : "missing");

  // 6. RkgVmHwNote：GPU 已下电（HALTED，另一个判定槽）：各自写一次首行，字段为 gpu halted / hw on 0
  Eng->Tdr.Active = 0;
  Eng->Tdr.Stage = 0;
  Eng->Tdr.Failed = 0;
  Dev->HwOn = FALSE;
  kshim_mmio_trace_clear();
  upd = TRUE;
  mark = KmdLogMark();
  RkgVmSetRoot(Vm, RootE, 512, TRUE, &upd);
  sprintf_s(want, sizeof want,
    "vm: set root (vm %u, AS1, va 0 size 0) without hardware access: gpu halted (Tdr.Active 0 stage 0 failed 0, engine 1, "
    "hw on 0 broken 0, AS enabled 1); the root is recorded only, the AS is enabled with it after the reset / engine stop; "
    "later occurrences of this reason are only counted", Vm->Id);
  KCHECK(upd == FALSE && Vm->RootPa == RootE && kshim_mmio_trace_count() == 0 && KmdLogFind(mark, want) != NULL,
    "RkgVmHwNote HALTED (HwOn = FALSE): AsUpdated %u (want 0), RootPa 0x%llx (want 0x%llx recorded), %lu MMIO access(es) "
    "(want 0), reason line '%s' %s", upd, Vm->RootPa, RootE, kshim_mmio_trace_count(), want,
    KmdLogFind(mark, want) ? "written" : "missing");

  mark = KmdLogMark();
  upd = TRUE;
  RkgVmSetRoot(Vm, RootC, 512, TRUE, &upd);
  KCHECK(upd == FALSE && Vm->RootPa == RootC && KmdLogFind(mark, "without hardware access") == NULL && kshim_mmio_trace_count() == 0,
    "second HALTED root record: AsUpdated %u (want 0), RootPa 0x%llx (want 0x%llx), a second reason line %s (want none), "
    "%lu MMIO access(es) (want 0)", upd, Vm->RootPa, RootC,
    KmdLogFind(mark, "without hardware access") ? "written" : "not written", kshim_mmio_trace_count());

  Dev->HwOn = TRUE;
  RkgDxgkDestroyProcess(Dev, (HANDLE)P);
  KCHECK(Eng->As[1].Vm == NULL && Eng->UserAsUsed == 0 && Eng->AsAllocMask == 1u && GpuRegIs64(AS_TRANSTAB(1), 0ull) &&
         GpuRegIs64(AS_TRANSCFG(1), MCUPT_TRANSCFG_UNMAPPED),
    "process destroy releases AS1: As[1].Vm %p, UserAsUsed %ld, AsAllocMask 0x%x (want NULL, 0, 1), TRANSTAB 0x%llx:0x%llx, "
    "TRANSCFG 0x%llx:0x%llx (want 0 and UNMAPPED)", Eng->As[1].Vm, Eng->UserAsUsed, Eng->AsAllocMask,
    kshim_mmio_peek32(GPU_MMIO_PHYS + AS_TRANSTAB(1) + 4u), kshim_mmio_peek32(GPU_MMIO_PHYS + AS_TRANSTAB(1)),
    kshim_mmio_peek32(GPU_MMIO_PHYS + AS_TRANSCFG(1) + 4u), kshim_mmio_peek32(GPU_MMIO_PHYS + AS_TRANSCFG(1)));
  GpuWinDrop(Dev);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

static VOID TestMemVmReleaseAllAs(VOID)
{
  KmdCaseBegin("mem-vm-release-all-as");
  PGPU_DEVICE Dev = MemDevAdd();
  PRKG_ENGINE Eng = RkgEng(Dev);
  (VOID)GpuWinAdd(Dev);
  kshim_mmio_poke32(GPU_MMIO_PHYS + GPU_INT_BASE + INT_RAWSTAT, GPU_IRQ_CLEAN_CACHES_COMPLETED);
  Dev->HwOn = TRUE;
  Dev->HwState = RK3588GPU_HW_FW_RUNNING;
  Eng->State = RKGPU_ENGINE_READY;
  Eng->GpuInfo.as_present = (uint32_t)GPU_EXPECT_AS_PRESENT;

  PRKG_PROCESS P[3];
  for (ULONG i = 0; i < 3; i++) {
    P[i] = ProcCreate(Dev, (HANDLE)(ULONG_PTR)(0x6200 + i));
    BOOLEAN upd = TRUE;
    RkgVmSetRoot(P[i]->Vm, 0x0000002000000000ull + (ULONG64)i * 0x100000ull, 512, TRUE, &upd);
    KCHECK(upd == FALSE && P[i]->Vm->RootPa == 0x0000002000000000ull + (ULONG64)i * 0x100000ull,
      "process %lu root recorded before any AS is bound (AsUpdated %u, RootPa 0x%llx)", i, upd, P[i]->Vm->RootPa);
  }

  // 1. 三个 VM 绑到 AS1..3，进 LRU 后调用 RkgVmReleaseAllAs(TouchHw = TRUE)
  RkgHwGateShared(Eng);
  BOOLEAN activeOk = TRUE;
  for (ULONG i = 0; i < 3; i++) {
    NTSTATUS st = RkgVmActive(P[i]->Vm);
    if (st != STATUS_SUCCESS || P[i]->Vm->AsId != (LONG)i + 1 || P[i]->Vm->ActiveCnt != 1 || Eng->As[i + 1].Vm != P[i]->Vm) activeOk = FALSE;
  }
  RkgHwGateRelease(Eng);
  for (ULONG i = 0; i < 3; i++) RkgVmIdle(P[i]->Vm);
  KCHECK(activeOk && Eng->UserAsUsed == 3 && Eng->AsAllocMask == 0xFu && IsListEmpty(&Eng->AsLru) == FALSE &&
         P[0]->Vm->ActiveCnt == 0 && P[1]->Vm->ActiveCnt == 0 && P[2]->Vm->ActiveCnt == 0,
    "three VMs bound to AS1..3 and idled: active %u, AsAllocMask 0x%x (want 0x1 | bits 1..3 = 0xF), UserAsUsed %ld (want 3), "
    "LRU empty %u (want 0), ActiveCnt %ld/%ld/%ld (want 0)", activeOk, Eng->AsAllocMask, Eng->UserAsUsed,
    IsListEmpty(&Eng->AsLru), P[0]->Vm->ActiveCnt, P[1]->Vm->ActiveCnt, P[2]->Vm->ActiveCnt);

  kshim_mmio_trace_clear();
  RkgHwGateExclusive(Eng);
  RkgVmReleaseAllAs(Eng, TRUE);
  RkgHwGateRelease(Eng);

  BOOLEAN slotsOk = TRUE;
  for (ULONG a = 1; a < GPU_AS_COUNT; a++) if (Eng->As[a].Vm != NULL) slotsOk = FALSE;
  BOOLEAN vmsOk = TRUE;
  for (ULONG i = 0; i < 3; i++) {
    if (P[i]->Vm->AsId != -1 || P[i]->Vm->ActiveCnt != 0) vmsOk = FALSE;
  }
  KCHECK(slotsOk && vmsOk && Eng->AsAllocMask == 1u && Eng->UserAsUsed == 0 && IsListEmpty(&Eng->AsLru),
    "RkgVmReleaseAllAs(TRUE): all As[1..7].Vm NULL %u (want 1), every VM AsId -1 and ActiveCnt 0 %u, AsAllocMask 0x%x (want 1), "
    "UserAsUsed %ld (want 0), LRU empty %u (want 1), Vm AsId %ld/%ld/%ld", slotsOk, vmsOk, Eng->AsAllocMask, Eng->UserAsUsed,
    IsListEmpty(&Eng->AsLru), P[0]->Vm->AsId, P[1]->Vm->AsId, P[2]->Vm->AsId);

  BOOLEAN regsOk = TRUE;
  BOOLEAN orderOk = TRUE;
  for (ULONG a = 1; a <= 3; a++) {
    if (!GpuRegIs64(AS_TRANSTAB(a), 0ull) || !GpuRegIs64(AS_MEMATTR(a), 0ull) ||
        !GpuRegIs64(AS_TRANSCFG(a), MCUPT_TRANSCFG_UNMAPPED) || !GpuRegIs32(AS_COMMAND(a), AS_COMMAND_UPDATE)) regsOk = FALSE;
    ULONG u = MmioFindWriteVal(GPU_MMIO_PHYS + AS_COMMAND(a), AS_COMMAND_UPDATE, 0);
    ULONG c = (u != MAXULONG) ? MmioFindWriteVal(GPU_MMIO_PHYS + GPU_CMD, GPU_FLUSH_CLEAN_INV, u) : MAXULONG;
    if (u == MAXULONG || c == MAXULONG) orderOk = FALSE;
  }
  ULONG flushN = MmioCountWriteVal(GPU_MMIO_PHYS + GPU_CMD, GPU_FLUSH_CLEAN_INV);
  ULONG updN = 0;
  for (ULONG a = 1; a <= 3; a++) updN += MmioCountWriteVal(GPU_MMIO_PHYS + AS_COMMAND(a), AS_COMMAND_UPDATE);
  KCHECK(regsOk && orderOk && flushN == 3u && updN == 3u && Dev->Irq[RK3588GPU_IRQ_MMU].Info.Mask == 0 &&
         GpuRegIs32(MMU_INT_BASE + INT_MASK, 0),
    "each released AS gets UNMAPPED (TRANSTAB 0, MEMATTR 0, TRANSCFG = 0x%llx, UPDATE) followed by a cache flush: registers ok %u, "
    "UPDATE before GPU_CMD flush for each %u, GPU_CMD flush writes %lu (want 3), UPDATE writes %lu (want 3), MMU mask 0x%lx/0x%x "
    "(want 0)", MCUPT_TRANSCFG_UNMAPPED, regsOk, orderOk, flushN, updN, Dev->Irq[RK3588GPU_IRQ_MMU].Info.Mask,
    kshim_mmio_peek32(GPU_MMIO_PHYS + MMU_INT_BASE + INT_MASK));

  // 2. TouchHw = FALSE（复位⑤只改账）：不写 AS 命令也不清缓存；只把软件屏蔽里用户 AS 的位去掉
  RkgHwGateShared(Eng);
  BOOLEAN rebindOk = TRUE;
  for (ULONG i = 0; i < 2; i++) {
    NTSTATUS st = RkgVmActive(P[i]->Vm);
    if (st != STATUS_SUCCESS || P[i]->Vm->AsId != (LONG)i + 1) rebindOk = FALSE;
  }
  RkgHwGateRelease(Eng);
  GpuSetMask(Dev, RK3588GPU_IRQ_MMU, 0xFFu);
  KCHECK(rebindOk && Eng->UserAsUsed == 2 && Eng->AsAllocMask == 0x7u && Dev->Irq[RK3588GPU_IRQ_MMU].Info.Mask == 0xFFu &&
         GpuRegIs32(MMU_INT_BASE + INT_MASK, 0xFFu),
    "two VMs re-bound to AS1..2: ok %u, UserAsUsed %ld (want 2), AsAllocMask 0x%x (want 0x7), MMU mask 0x%lx/0x%x (set to 0xFF)",
    rebindOk, Eng->UserAsUsed, Eng->AsAllocMask, Dev->Irq[RK3588GPU_IRQ_MMU].Info.Mask,
    kshim_mmio_peek32(GPU_MMIO_PHYS + MMU_INT_BASE + INT_MASK));

  kshim_mmio_trace_clear();
  RkgHwGateExclusive(Eng);
  RkgVmReleaseAllAs(Eng, FALSE);
  RkgHwGateRelease(Eng);
  slotsOk = TRUE;
  for (ULONG a = 1; a < GPU_AS_COUNT; a++) if (Eng->As[a].Vm != NULL) slotsOk = FALSE;
  KCHECK(slotsOk && Eng->AsAllocMask == 1u && Eng->UserAsUsed == 0 && P[0]->Vm->AsId == -1 && P[1]->Vm->AsId == -1 &&
         Dev->Irq[RK3588GPU_IRQ_MMU].Info.Mask == 1u && kshim_mmio_trace_count() == 0,
    "RkgVmReleaseAllAs(FALSE): slots clear %u, AsAllocMask 0x%x (want 1), UserAsUsed %ld (want 0), Vm AsId %ld/%ld (want -1), "
    "software MMU mask 0x%lx (want 1: only AS0 left; the register stays as hardware reset left it), %lu MMIO access(es) (want 0)",
    slotsOk, Eng->AsAllocMask, Eng->UserAsUsed, P[0]->Vm->AsId, P[1]->Vm->AsId,
    Dev->Irq[RK3588GPU_IRQ_MMU].Info.Mask, kshim_mmio_trace_count());

  for (ULONG i = 0; i < 3; i++) RkgDxgkDestroyProcess(Dev, (HANDLE)P[i]);
  GpuWinDrop(Dev);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// 立即路径的 UPDATE 网格：Flags.Repeat 与可选的 NotifyEviction。Pte 只有一项（Repeat）。
static NTSTATUS PgUpdateImmediateEx(PGPU_DEVICE Dev, PRKG_PROCESS P, VM_PT *T, UINT Level, ULONG64 FirstVa, UINT Start, UINT Num,
                                    const DXGK_PTE *Pte, BOOLEAN Evict)
{
  DXGKARG_BUILDPAGINGBUFFER a;
  RtlZeroMemory(&a, sizeof a);
  a.Operation = DXGK_OPERATION_UPDATE_PAGE_TABLE;
  a.UpdatePageTable.PageTableLevel = Level;
  a.UpdatePageTable.PageTableAddress.CpuVirtual = (PVOID)T->Va;
  a.UpdatePageTable.hProcess = (HANDLE)P;
  a.UpdatePageTable.UpdateMode = DXGK_PAGETABLEUPDATE_CPU_VIRTUAL;
  a.UpdatePageTable.pPageTableEntries = (DXGK_PTE *)Pte;
  a.UpdatePageTable.StartIndex = Start;
  a.UpdatePageTable.NumPageTableEntries = Num;
  a.UpdatePageTable.Flags.Repeat = 1;
  a.UpdatePageTable.Flags.NotifyEviction = Evict ? 1 : 0;
  a.UpdatePageTable.FirstPteVirtualAddress = FirstVa;
  return RkgDxgkBuildPagingBuffer(Dev, &a);
}

static VOID TestPgVaPaAndRecordClose(VOID)
{
  KmdCaseBegin("pg-vapa-fallback-close");
  PGPU_DEVICE Dev = MemDevAdd();
  PRKG_PROCESS P = ProcCreate(Dev, (HANDLE)(ULONG_PTR)0x6300);
  VM_PT t;
  PtAlloc(&t);
  DXGK_PTE pte[2];
  RtlZeroMemory(pte, sizeof pte);
  for (ULONG i = 0; i < 2; i++) {
    pte[i].Valid = 1;
    pte[i].PageAddress = (0x20000000ull >> PAGE_SHIFT) + i;
  }
  DXGKARG_BUILDPAGINGBUFFER a;
  ULONG64 priv[PG_PRIV_MAX / sizeof(ULONG64)];
  ULONG64 dma[PG_DMA_BYTES / sizeof(ULONG64)];
  RtlZeroMemory(&a, sizeof a);
  RtlZeroMemory(priv, sizeof priv);
  RtlZeroMemory(dma, sizeof dma);
  a.Operation = DXGK_OPERATION_UPDATE_PAGE_TABLE;
  a.UpdatePageTable.PageTableLevel = 0;
  a.UpdatePageTable.PageTableAddress.CpuVirtual = (PVOID)t.Va;
  a.UpdatePageTable.hProcess = (HANDLE)P;
  a.UpdatePageTable.UpdateMode = DXGK_PAGETABLEUPDATE_CPU_VIRTUAL;
  a.UpdatePageTable.pPageTableEntries = pte;
  a.UpdatePageTable.StartIndex = BOARD_PT_IDX;
  a.UpdatePageTable.NumPageTableEntries = 2;
  a.UpdatePageTable.FirstPteVirtualAddress = BOARD_PT_VA;
  a.pDmaBuffer = dma;
  a.DmaSize = sizeof dma;
  a.pDmaBufferPrivateData = priv;
  a.DmaBufferPrivateDataSize = PG_PRIV_BYTES;

  // 1. 记录路径锁页表页失败（注入第一次分配：IoAllocateMdl 返回 NULL）：退回立即路径前用 RkgPgVaPa 核对同一页。
  //    正常时 RkgPgVaPa(Va) 等于锁前观测到的页框 PA（非 0），当场把两项写入；它返回 0 时核对不过、一项不写。
  ULONG64 expDesc[2];
  for (ULONG i = 0; i < 2; i++) {
    // hAllocation 为空（dxgkrnl 自有的叶表）时生成侧并入 UNCACHED，页描述符走非缓存属性模板
    expDesc[i] = McuPtAttr(0, 0, 0) | (((0x20000000ull + (ULONG64)i * PAGE_SIZE)) & MCUPT_PA_MASK);
  }
  ULONG inj0 = kshim_alloc_failures();
  LONG bad0 = RkgDiagReadPg(Dev, RKG_PGC_BAD);
  LONG imm0 = RkgDiagReadPg(Dev, RKG_PGC_IMMEDIATE);
  LONG wr0 = RkgDiagReadPg(Dev, RKG_PGC_PTE_WRITTEN);
  ULONG mark = KmdLogMark();
  kshim_fail_alloc_at(1);
  NTSTATUS st = RkgDxgkBuildPagingBuffer(Dev, &a);
  a.pDmaBuffer = NULL;
  a.pDmaBufferPrivateData = NULL;
  KCHECK(st == STATUS_SUCCESS && kshim_alloc_failures() == inj0 + 1 &&
         t.Va[BOARD_PT_IDX] == expDesc[0] && t.Va[BOARD_PT_IDX + 1] == expDesc[1] &&
         RkgDiagReadPg(Dev, RKG_PGC_BAD) == bad0 + 1 && RkgDiagReadPg(Dev, RKG_PGC_IMMEDIATE) == imm0 + 1 &&
         RkgDiagReadPg(Dev, RKG_PGC_PTE_WRITTEN) == wr0 + 2 &&
         KmdLogFind(mark, "written in place inside the DDI instead (fallback #") != NULL &&
         KmdLogFind(mark, "no longer maps the page") == NULL,
    "record path with IoAllocateMdl failing: status 0x%08lx, injected %lu (want 1), entries %u..%u = 0x%llx 0x%llx (want "
    "0x%llx 0x%llx written), bad +%ld (want 1), immediate +%ld (want 1), pte_written +%ld (want 2), fallback-in-place line %s, "
    "'no longer maps' line %s", st, kshim_alloc_failures() - inj0, BOARD_PT_IDX, BOARD_PT_IDX + 1, t.Va[BOARD_PT_IDX],
    t.Va[BOARD_PT_IDX + 1], expDesc[0], expDesc[1], RkgDiagReadPg(Dev, RKG_PGC_BAD) - bad0,
    RkgDiagReadPg(Dev, RKG_PGC_IMMEDIATE) - imm0, RkgDiagReadPg(Dev, RKG_PGC_PTE_WRITTEN) - wr0,
    KmdLogFind(mark, "written in place inside the DDI instead (fallback #") ? "yes" : "no",
    KmdLogFind(mark, "no longer maps the page") ? "yes" : "no");

  // 2. 页表解除映射（保留宿主块以免被别的分配复用）：RkgPgVaPa(oldVa) 返回 0，回退核对不过、一项不写
  PVOID oldVa = (PVOID)t.Va;
  MmUnmapLockedPages((PVOID)t.Va, t.Mdl);
  ULONG64 oldPa = (ULONG64)MmGetPhysicalAddress(oldVa).QuadPart;
  bad0 = RkgDiagReadPg(Dev, RKG_PGC_BAD);
  imm0 = RkgDiagReadPg(Dev, RKG_PGC_IMMEDIATE);
  wr0 = RkgDiagReadPg(Dev, RKG_PGC_PTE_WRITTEN);
  mark = KmdLogMark();
  a.UpdatePageTable.PageTableAddress.CpuVirtual = oldVa;
  a.pDmaBuffer = dma;
  a.DmaSize = sizeof dma;
  a.pDmaBufferPrivateData = priv;
  a.DmaBufferPrivateDataSize = PG_PRIV_BYTES;
  st = RkgDxgkBuildPagingBuffer(Dev, &a);
  a.pDmaBuffer = NULL;
  a.pDmaBufferPrivateData = NULL;
  KCHECK(st == STATUS_SUCCESS && oldPa == 0 && RkgDiagReadPg(Dev, RKG_PGC_BAD) == bad0 + 1 &&
         RkgDiagReadPg(Dev, RKG_PGC_IMMEDIATE) == imm0 + 1 && RkgDiagReadPg(Dev, RKG_PGC_PTE_WRITTEN) == wr0 &&
         KmdLogFind(mark, "no longer maps the page it did when the operation started") != NULL &&
         KmdLogFind(mark, "(level 0) not written (fallback #") != NULL,
    "record path with an unmapped page-table VA %p: status 0x%08lx, MmGetPhysicalAddress = 0x%llx (want 0), bad +%ld (want 1), "
    "immediate +%ld (want 1: fallback taken), pte_written +%ld (want 0), not-written line %s", oldVa, st, oldPa,
    RkgDiagReadPg(Dev, RKG_PGC_BAD) - bad0, RkgDiagReadPg(Dev, RKG_PGC_IMMEDIATE) - imm0,
    RkgDiagReadPg(Dev, RKG_PGC_PTE_WRITTEN) - wr0,
    KmdLogFind(mark, "no longer maps the page it did when the operation started") ? "present" : "missing");
  MmFreePagesFromMdl(t.Mdl);
  ExFreePool(t.Mdl);
  t.Mdl = NULL;
  t.Va = NULL;

  // 3. 记录路径正常执行：执行完 RkgPgPtClose 解掉记录映射再结束页表锁（不留 open without close），页表锁计数归零
  VM_PT t2;
  PG_QUEUED q;
  PtAlloc(&t2);
  st = PgQueueLeafUpdate(Dev, P, &t2, &q);
  LONG written = RkgDiagReadPg(Dev, RKG_PGC_PTE_WRITTEN);
  mark = KmdLogMark();
  LONG exec0 = RkgDiagReadPg(Dev, RKG_PGC_EXECUTED);
  ULONG done = PgRunQueued(Dev, &q);
  BOOLEAN ok = TRUE;
  for (ULONG i = 0; i < BOARD_PT_N; i++) {
    if ((t2.Va[BOARD_PT_IDX + i] & MCUPT_PA_MASK) != ((BOARD_PT_PFN + i) << PAGE_SHIFT)) ok = FALSE;
  }
  KCHECK(st == STATUS_SUCCESS && done == 1u && ok && RkgDiagReadPg(Dev, RKG_PGC_PTE_WRITTEN) == written + (LONG)BOARD_PT_N &&
         PgInFlight(Dev) == 0 && PgLocked(Dev) == PgUnlocked(Dev) &&
         KmdLogFind(mark, "open without close") == NULL && RkgDiagReadPg(Dev, RKG_PGC_EXECUTED) == exec0 + 1,
    "queued record execution closes its page-table mapping before ending the lock: status 0x%08lx, %lu record(s), entries ok %u, "
    "pte_written +%ld (want +%u), in flight %lld (want 0), locked/unlocked %lld/%lld, 'open without close' line %s; the record "
    "was executed once: executed +%ld (want 1; the executed line itself is sampled, KMD-DIAG-KLOG)",
    st, done, ok, RkgDiagReadPg(Dev, RKG_PGC_PTE_WRITTEN) - written, BOARD_PT_N, PgInFlight(Dev), PgLocked(Dev),
    PgUnlocked(Dev), KmdLogFind(mark, "open without close") ? "present" : "absent", RkgDiagReadPg(Dev, RKG_PGC_EXECUTED) - exec0);
  PtFree(&t2);
  RkgDxgkDestroyProcess(Dev, (HANDLE)P);
  PgCaseEnd(Dev, "pg-vapa-fallback-close");
  KmdCaseEnd();
}

static VOID TestPgResvLinkedCount(VOID)
{
  KmdCaseBegin("pg-resv-linked-count");
  PGPU_DEVICE Dev = MemDevAdd();
  PRKG_PROCESS P = ProcCreate(Dev, (HANDLE)(ULONG_PTR)0x6400);
  DXGK_PTE inval;
  RtlZeroMemory(&inval, sizeof inval);
  VM_PT t1, t2, t3;
  PtAlloc(&t1);
  PtAlloc(&t2);
  PtAlloc(&t3);
  KCHECK(P->LeafCount == RKG_RESV_LEAVES && LinkedBitCount(P) == 0 && !RkgProcessResvLinked((HANDLE)P),
    "fresh process: %lu leaf tables, %lu linked (want 0), ResvLinked %u (want 0)", P->LeafCount, LinkedBitCount(P),
    RkgProcessResvLinked((HANDLE)P));

  // 1. level-1 覆盖预留区槽 0..3（4 个 2 MiB 段）：改写为 KMD 叶表描述符并置链接位 0..3
  ULONG mark = KmdLogMark();
  NTSTATUS st = PgUpdateImmediateEx(Dev, P, &t1, 1, 0x200000ull, 1, 4, &inval, FALSE);
  BOOLEAN entriesOk = TRUE;
  for (ULONG i = 0; i < 4; i++) {
    if ((t1.Va[1 + i] & MCUPT_PA_MASK) != (P->LeafPa[i] & MCUPT_PA_MASK) ||
        (t1.Va[1 + i] & MCUPT_DESC_TYPE_MASK) != MCUPT_DESC_TABLE) entriesOk = FALSE;
  }
  RKG_PT_QUERY Q;
  RtlZeroMemory(&Q, sizeof Q);
  NTSTATUS qst = RkgProcessQueryPt((HANDLE)P, P->ResvStart, &Q);
  KCHECK(st == STATUS_SUCCESS && entriesOk && P->LinkedMask[0] == 0x0FL && P->LinkedMask[1] == 0 &&
         P->LinkedMask[2] == 0 && P->LinkedMask[3] == 0 && LinkedBitCount(P) == 4 && !RkgProcessResvLinked((HANDLE)P) &&
         qst == STATUS_SUCCESS && Q.LinkedMask == 0x0Fu && (Q.Flags & RKG_PTQ_F_LINKED) == 0 &&
         KmdLogFind(mark, "linked 4/128") != NULL,
    "level-1 slots 0..3 rewritten to KMD leaf descriptors: status 0x%08lx, entries ok %u (t1[1] = 0x%llx, LeafPa[0] = 0x%llx), "
    "LinkedMask[0] 0x%x (want 0xF), linked bits %lu (want 4), QueryPt status 0x%08lx mask 0x%x flags 0x%x, log 'linked 4/128' %s",
    st, entriesOk, t1.Va[1], P->LeafPa[0], (ULONG)P->LinkedMask[0], LinkedBitCount(P), qst, Q.LinkedMask, Q.Flags,
    KmdLogFind(mark, "linked 4/128") ? "present" : "missing");

  // 2. 再挂槽 4..6（3 个）：链接位 0..6，共 7 张
  mark = KmdLogMark();
  st = PgUpdateImmediateEx(Dev, P, &t2, 1, 0xA00000ull, 5, 3, &inval, FALSE);
  entriesOk = TRUE;
  for (ULONG i = 0; i < 3; i++) {
    if ((t2.Va[5 + i] & MCUPT_PA_MASK) != (P->LeafPa[4 + i] & MCUPT_PA_MASK) ||
        (t2.Va[5 + i] & MCUPT_DESC_TYPE_MASK) != MCUPT_DESC_TABLE) entriesOk = FALSE;
  }
  KCHECK(st == STATUS_SUCCESS && entriesOk && P->LinkedMask[0] == 0x7Fu && LinkedBitCount(P) == 7 &&
         KmdLogFind(mark, "linked 7/128") != NULL,
    "second level-1 update slots 4..6: status 0x%08lx, entries ok %u, LinkedMask[0] 0x%x (want 0x7F), linked bits %lu (want 7), "
    "log 'linked 7/128' %s", st, entriesOk, (ULONG)P->LinkedMask[0], LinkedBitCount(P),
    KmdLogFind(mark, "linked 7/128") ? "present" : "missing");

  // 3. 驱逐通知清槽 0..1（2 个）：生成时清位并记计数（7 - 2 = 5），执行时不再置回
  mark = KmdLogMark();
  st = PgUpdateImmediateEx(Dev, P, &t3, 1, 0x200000ull, 1, 2, &inval, TRUE);
  KCHECK(st == STATUS_SUCCESS && P->LinkedMask[0] == 0x7Cu && LinkedBitCount(P) == 5 &&
         KmdLogFind(mark, "linked now 5/128") != NULL &&
         KmdLogFind(mark, "linked 5/128, eviction pending: not marked linked") != NULL,
    "eviction notify for slots 0..1: status 0x%08lx, LinkedMask[0] 0x%x (want 0x7C), linked bits %lu (want 5), log 'linked now "
    "5/128' %s", st, (ULONG)P->LinkedMask[0], LinkedBitCount(P),
    KmdLogFind(mark, "linked now 5/128") ? "present" : "missing");

  // 4. 根级（level 3）写无效：整条脱链，链接位清 0，RkgPgEvictHook 记 (0/128 linked now)
  mark = KmdLogMark();
  st = PgUpdateImmediateEx(Dev, P, &t3, 3, 0ull, 0, 1, &inval, FALSE);
  KCHECK(st == STATUS_SUCCESS && P->LinkedMask[0] == 0 && P->LinkedMask[1] == 0 && P->LinkedMask[2] == 0 &&
         P->LinkedMask[3] == 0 && LinkedBitCount(P) == 0 && !RkgProcessResvLinked((HANDLE)P) &&
         KmdLogFind(mark, "pg resv unlink:") != NULL && KmdLogFind(mark, "unlinked (0/128 linked now)") != NULL,
    "level-3 invalid update unlinks the reservation: status 0x%08lx, LinkedMask 0x%x/0x%x/0x%x/0x%x (want all 0), linked bits %lu, "
    "ResvLinked %u, unlink line %s, evict-hook count line %s", st, (ULONG)P->LinkedMask[0], (ULONG)P->LinkedMask[1],
    (ULONG)P->LinkedMask[2], (ULONG)P->LinkedMask[3], LinkedBitCount(P), RkgProcessResvLinked((HANDLE)P),
    KmdLogFind(mark, "pg resv unlink:") ? "present" : "missing",
    KmdLogFind(mark, "unlinked (0/128 linked now)") ? "present" : "missing");

  PtFree(&t1);
  PtFree(&t2);
  PtFree(&t3);
  RkgDxgkDestroyProcess(Dev, (HANDLE)P);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

static PRKG_PROCESS ProcCreateEx(PGPU_DEVICE Dev, HANDLE Dxgk, BOOLEAN VmProc, BOOLEAN VmWorker, BOOLEAN Sys, HANDLE hWorker,
                                 PCWSTR Name, UINT NameChars)
{
  DXGKARG_CREATEPROCESS a;
  RtlZeroMemory(&a, sizeof a);
  a.hDxgkProcess = Dxgk;
  a.Flags.SystemProcess = Sys ? 1 : 0;
  a.Flags.VirtualMachineProcess = VmProc ? 1 : 0;
  a.Flags.VirtualMachineWorkerProcess = VmWorker ? 1 : 0;
  a.hKmdVmWorkerProcess = hWorker;
  a.pProcessName = (WCHAR *)Name;
  a.ProcessNameLength = NameChars;
  NTSTATUS st = RkgDxgkCreateProcess(Dev, &a);
  KCHECK(NT_SUCCESS(st) && a.hKmdProcess != NULL, "CreateProcessEx(flags 0x%x, worker %p, name %p): status 0x%08lx, hKmdProcess %p",
    a.Flags.Value, hWorker, Name, st, a.hKmdProcess);
  return (PRKG_PROCESS)a.hKmdProcess;
}

static VOID TestPgProcessVmAttr(VOID)
{
  KmdCaseBegin("pg-process-vm-attr");
  PGPU_DEVICE Dev = MemDevAdd();
  PRKG_PROCESS Host = ProcCreate(Dev, (HANDLE)(ULONG_PTR)0x6500);
  PRKG_PROCESS Worker = ProcCreateEx(Dev, (HANDLE)(ULONG_PTR)0x6501, FALSE, TRUE, TRUE, NULL, NULL, 0);
  static const WCHAR GuestName[] = L"guest";
  PRKG_PROCESS Guest = ProcCreateEx(Dev, (HANDLE)(ULONG_PTR)0x6502, TRUE, FALSE, TRUE, (HANDLE)Worker, GuestName,
                                    RTL_NUMBER_OF(GuestName));
  PRKG_PROCESS Unlinked = ProcCreateEx(Dev, (HANDLE)(ULONG_PTR)0x6503, TRUE, FALSE, TRUE, NULL, GuestName,
                                       RTL_NUMBER_OF(GuestName));
  KCHECK(Worker != NULL && Guest != NULL && Guest->VmWorker == Worker && Worker->VmGuestCount == 1 &&
         Unlinked != NULL && Unlinked->VmWorker == NULL && Guest->VmNameChars == 5,
    "process creation: worker %p, guest %p VmWorker %p (want worker), worker guest count %ld (want 1), unlinked VmWorker %p "
    "(want NULL), guest name chars %lu (want 5)", Worker, Guest, Guest ? Guest->VmWorker : NULL,
    Worker ? Worker->VmGuestCount : -1, Unlinked ? Unlinked->VmWorker : NULL, Guest ? Guest->VmNameChars : 0);

  GUID guid = { 0x00112233u, 0x4455u, 0x6677u, { 0x88, 0x99, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF } };
  DXGKARG_SETVIRTUALMACHINEDATA sv;
  RtlZeroMemory(&sv, sizeof sv);
  sv.hKmdVmWorkerProcess = (HANDLE)Worker;
  sv.pVmGuid = &guid;
  sv.Flags.SecureVirtualMachine = 1;
  NTSTATUS st = RkgDxgkSetVirtualMachineData(Dev, &sv);
  KCHECK(st == STATUS_SUCCESS && Worker->VmRecorded == 1 && memcmp(&Worker->VmGuid, &guid, sizeof guid) == 0 &&
         Worker->VmSecure == 1 && Worker->VmLinux == 0,
    "SetVirtualMachineData: status 0x%08lx, worker recorded %ld (want 1), guid match %u, secure %lu, linux %lu", st,
    Worker->VmRecorded, memcmp(&Worker->VmGuid, &guid, sizeof guid) == 0, Worker->VmSecure, Worker->VmLinux);

  RKG_VM_ATTR A, HostA, WorkerA, UnlinkedA;
  PRKG_PROCESS W = NULL;
  RtlZeroMemory(&A, sizeof A);
  RkgProcessVmAttr(NULL, &A, &W);
  KCHECK(A.Attr == 0 && W == NULL && A.NameChars == 0,
    "RkgProcessVmAttr(NULL): Attr %u (want 0), Worker %p (want NULL), NameChars %u", A.Attr, W, A.NameChars);

  RkgProcessVmAttr(Host, &HostA, &W);
  KCHECK(HostA.Attr == 0 && W == NULL,
    "RkgProcessVmAttr(host): Attr %u (want 0), Worker %p (want NULL)", HostA.Attr, W);

  RkgProcessVmAttr(Worker, &WorkerA, &W);
  KCHECK(WorkerA.Attr == 0 && W == NULL,
    "RkgProcessVmAttr(worker itself): Attr %u (want 0: treated as host), Worker %p (want NULL)", WorkerA.Attr, W);

  RkgProcessVmAttr(Guest, &A, &W);
  KCHECK(A.Attr == 2 && W == Worker && memcmp(&A.Guid, &guid, sizeof guid) == 0 && A.NameChars == 5 &&
         memcmp(A.Name, GuestName, 5 * sizeof(WCHAR)) == 0 && A.Name[5] == 0,
    "RkgProcessVmAttr(guest): Attr %u (want 2), Worker %p (want %p), guid match %u, NameChars %u (want 5), name match %u", A.Attr,
    W, Worker, memcmp(&A.Guid, &guid, sizeof guid) == 0, A.NameChars,
    memcmp(A.Name, GuestName, 5 * sizeof(WCHAR)) == 0 && A.Name[5] == 0);

  RkgProcessVmAttr(Unlinked, &UnlinkedA, &W);
  KCHECK(UnlinkedA.Attr == 1 && W == NULL && UnlinkedA.NameChars == 0,
    "RkgProcessVmAttr(guest with no worker record): Attr %u (want 1), Worker %p (want NULL), NameChars %u (want 0)", UnlinkedA.Attr,
    W, UnlinkedA.NameChars);

  char buf[RKG_PV_ATTR_TEXT_MAX];
  memset(buf, 0x5A, sizeof buf);
  PCSTR r = RkgProcessVmAttrFormat(&HostA, "faults", buf, sizeof buf);
  KCHECK(r == buf && buf[0] == '\0',
    "RkgProcessVmAttrFormat(host): returned %p (want %p), text '%s' (want empty)", r, buf, buf);

  A.Count = 7;
  memset(buf, 0x5A, sizeof buf);
  r = RkgProcessVmAttrFormat(&A, "faults", buf, sizeof buf);
  KCHECK(r == buf && strcmp(buf, ", vm 00112233-4455-6677-8899-aabbccddeeff (guest) faults 7") == 0,
    "RkgProcessVmAttrFormat(guest, 7 faults): text '%s' (want ', vm 00112233-4455-6677-8899-aabbccddeeff (guest) faults 7')", buf);

  memset(buf, 0x5A, sizeof buf);
  r = RkgProcessVmAttrFormat(&A, NULL, buf, sizeof buf);
  KCHECK(r == buf && strcmp(buf, ", vm 00112233-4455-6677-8899-aabbccddeeff (guest)") == 0,
    "RkgProcessVmAttrFormat(guest, no count word): text '%s' (want ', vm 00112233-4455-6677-8899-aabbccddeeff (guest)')", buf);

  UnlinkedA.Count = 3;
  memset(buf, 0x5A, sizeof buf);
  r = RkgProcessVmAttrFormat(&UnlinkedA, "timeouts", buf, sizeof buf);
  KCHECK(r == buf && strcmp(buf, ", vm unknown") == 0,
    "RkgProcessVmAttrFormat(vm unknown): text '%s' (want ', vm unknown')", buf);

  char small[8];
  memset(small, 0x5A, sizeof small);
  r = RkgProcessVmAttrFormat(&A, "faults", small, sizeof small);
  KCHECK(r == small && small[0] == '\0',
    "RkgProcessVmAttrFormat with an 8-byte buffer: text starts with 0x%02x (want 0, empty string when the buffer is too small)",
    (UCHAR)small[0]);

  RkgDxgkDestroyProcess(Dev, (HANDLE)Guest);
  RkgDxgkDestroyProcess(Dev, (HANDLE)Unlinked);
  RkgDxgkDestroyProcess(Dev, (HANDLE)Worker);
  RkgDxgkDestroyProcess(Dev, (HANDLE)Host);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// RkgProcessFromHandle（render.h 的内联）：只认 RKG_PROCESS_MAGIC。假对象核 NULL、活值、DEAD 与 0 四种取值；
// 真进程核 CreateProcess 交回的句柄认得出。DestroyProcess 之后对象可能已释放，DEAD 只用假对象核。
static VOID TestPgProcessFromHandle(VOID)
{
  KmdCaseBegin("pg-process-from-handle");
  PGPU_DEVICE Dev = MemDevAdd();
  static RKG_PROCESS Fake;
  PRKG_PROCESS R;

  RtlZeroMemory(&Fake, sizeof Fake);
  R = RkgProcessFromHandle(NULL);
  KCHECK(R == NULL, "RkgProcessFromHandle(NULL): %p (want NULL)", R);

  Fake.Magic = RKG_PROCESS_MAGIC;
  R = RkgProcessFromHandle((HANDLE)&Fake);
  KCHECK(R == &Fake, "RkgProcessFromHandle(magic RKG_PROCESS_MAGIC 0x%08lx): %p (want %p)", (ULONG)Fake.Magic, R, &Fake);

  Fake.Magic = RKG_PROCESS_MAGIC_DEAD;
  R = RkgProcessFromHandle((HANDLE)&Fake);
  KCHECK(R == NULL, "RkgProcessFromHandle(magic RKG_PROCESS_MAGIC_DEAD 0x%08lx): %p (want NULL: destroyed process)",
    (ULONG)Fake.Magic, R);

  Fake.Magic = 0;
  R = RkgProcessFromHandle((HANDLE)&Fake);
  KCHECK(R == NULL, "RkgProcessFromHandle(magic 0): %p (want NULL: not an object of this driver)", R);

  PRKG_PROCESS P = ProcCreate(Dev, (HANDLE)(ULONG_PTR)0x6D00);
  R = RkgProcessFromHandle((HANDLE)P);
  KCHECK(P != NULL && R == P, "RkgProcessFromHandle(CreateProcess handle %p): %p (want the same pointer), magic 0x%08lx", P, R,
    (P != NULL) ? (ULONG)P->Magic : 0u);
  if (P != NULL) {
    RkgDxgkDestroyProcess(Dev, (HANDLE)P);
  }
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

static VOID TestPgFenceUnmapAndGpuRead(VOID)
{
  KmdCaseBegin("pg-fence-unmap-gpu-read");
  PGPU_DEVICE Dev = MemDevAdd();

  // 1. RkgPagingFenceUnmap：参数缺一不动作；两个都给出时解除映射并释放 MDL
  ULONG out0 = kshim_mem_outstanding();
  PUCHAR buf = (PUCHAR)ExAllocatePool2(POOL_FLAG_NON_PAGED, PAGE_SIZE, RKG_POOL_TAG);
  KCHECK(buf != NULL, "fence test buffer allocated: %p", buf);
  PMDL mdl = IoAllocateMdl(buf, PAGE_SIZE, FALSE, FALSE, NULL);
  ULONG out1 = kshim_mem_outstanding();
  KCHECK(mdl != NULL && out1 == out0 + 2, "IoAllocateMdl(%p): MDL %p, %lu block(s) outstanding (want %lu = buffer + MDL)",
    buf, mdl, out1, out0 + 2);
  MmBuildMdlForNonPagedPool(mdl);
  PVOID va = MmMapLockedPagesSpecifyCache(mdl, KernelMode, MmCached, NULL, FALSE, NormalPagePriority);
  KCHECK(va != NULL && (mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA) != 0 && MmGetPhysicalAddress(va).QuadPart != 0,
    "mapping the non-paged MDL: va %p, MDL_MAPPED_TO_SYSTEM_VA %u, pa 0x%llx", va, (mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA) != 0,
    (ULONG64)MmGetPhysicalAddress(va).QuadPart);
  RkgPagingFenceUnmap(va, NULL);                      // Mdl 为空：只释放 MDL 的条件不成立，什么都不做
  RkgPagingFenceUnmap(NULL, NULL);
  KCHECK(kshim_mem_outstanding() == out1 && (mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA) != 0,
    "RkgPagingFenceUnmap(Va, NULL) and (NULL, NULL) are no-ops: %lu block(s) outstanding (want %lu), MDL still mapped %u (want 1)",
    kshim_mem_outstanding(), out1, (mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA) != 0);
  RkgPagingFenceUnmap(va, mdl);
  KCHECK(kshim_mem_outstanding() == out0 + 1,
    "RkgPagingFenceUnmap(Va, MDL) unmaps and frees the MDL: %lu block(s) outstanding (want %lu: only the pool buffer left)",
    kshim_mem_outstanding(), out0 + 1);
  ExFreePoolWithTag(buf, RKG_POOL_TAG);
  KCHECK(kshim_mem_outstanding() == out0, "after freeing the buffer: %lu block(s) outstanding (want %lu)",
    kshim_mem_outstanding(), out0);

  // 2. RkgPagingGpuRead：建四级页表（根→L2→L1→叶），把 Va 的一页映到数据页，按物理地址读回；跨到未映射页即停
  PRKG_PROCESS P = ProcCreate(Dev, (HANDLE)(ULONG_PTR)0x6600);
  const ULONG64 Va = 0x000012345000ull;
  VM_PT root, l2, l1, leaf, data;
  PtAlloc(&root);
  PtAlloc(&l2);
  PtAlloc(&l1);
  PtAlloc(&leaf);
  PtAlloc(&data);
  ULONG64 paRoot = (ULONG64)MmGetPhysicalAddress((PVOID)root.Va).QuadPart;
  ULONG64 paL2 = (ULONG64)MmGetPhysicalAddress((PVOID)l2.Va).QuadPart;
  ULONG64 paL1 = (ULONG64)MmGetPhysicalAddress((PVOID)l1.Va).QuadPart;
  ULONG64 paLeaf = (ULONG64)MmGetPhysicalAddress((PVOID)leaf.Va).QuadPart;
  ULONG64 paData = (ULONG64)MmGetPhysicalAddress((PVOID)data.Va).QuadPart;
  ULONG idx0 = (ULONG)((Va >> 39) & 0x1FFu), idx1 = (ULONG)((Va >> 30) & 0x1FFu), idx2 = (ULONG)((Va >> 21) & 0x1FFu);
  ULONG idx3 = (ULONG)((Va >> 12) & 0x1FFu);
  root.Va[idx0] = MCUPT_DESC_TABLE | (paL2 & MCUPT_PA_MASK);
  l2.Va[idx1] = MCUPT_DESC_TABLE | (paL1 & MCUPT_PA_MASK);
  l1.Va[idx2] = MCUPT_DESC_TABLE | (paLeaf & MCUPT_PA_MASK);
  leaf.Va[idx3] = MCUPT_DESC_TABLE | (paData & MCUPT_PA_MASK);
  PUCHAR Data = (PUCHAR)data.Va;
  for (ULONG i = 0; i < PAGE_SIZE; i++) Data[i] = (UCHAR)((i * 13u + 7u) & 0xFFu);
  BOOLEAN rootUp = FALSE;
  RkgVmSetRoot(P->Vm, paRoot, 512, TRUE, &rootUp);
  KCHECK(paRoot != 0 && paL2 != 0 && paL1 != 0 && paLeaf != 0 && paData != 0 && P->Vm->RootPa == paRoot && rootUp == FALSE,
    "page table chain for Va 0x%llx: root 0x%llx, l2 0x%llx, l1 0x%llx, leaf 0x%llx, data 0x%llx, Vm RootPa 0x%llx",
    Va, paRoot, paL2, paL1, paLeaf, paData, P->Vm->RootPa);

  PCSTR why = NULL;
  PVOID walk = RkgPagingGpuReadOpen(P, &why);
  KCHECK(walk != NULL && why != NULL && strcmp(why, "ok") == 0,
    "RkgPagingGpuReadOpen: walk %p, why '%s' (want non-NULL, 'ok')", walk, why ? why : "(null)");
  UCHAR got[32];
  memset(got, 0xCC, sizeof got);
  ULONG n = RkgPagingGpuRead(walk, Va, got, 16);
  BOOLEAN same = (n == 16);
  for (ULONG i = 0; same && i < 16; i++) if (got[i] != Data[i]) same = FALSE;
  KCHECK(same, "RkgPagingGpuRead(Va, 16): %lu byte(s) (want 16), contents %s (first 0x%02x, want 0x%02x)", n,
    same ? "match" : "differ", got[0], Data[0]);
  memset(got, 0xCC, sizeof got);
  n = RkgPagingGpuRead(walk, Va + 0x100ull, got, 16);
  same = (n == 16);
  for (ULONG i = 0; same && i < 16; i++) if (got[i] != Data[0x100u + i]) same = FALSE;
  KCHECK(same, "RkgPagingGpuRead(Va + 0x100, 16): %lu byte(s) (want 16), page offset and content match %s", n, same ? "yes" : "no");

  // 跨到未映射的下一页：只读到本页末尾 8 字节（页内偏移 + 页框换算精确到字节）
  memset(got, 0xCC, sizeof got);
  n = RkgPagingGpuRead(walk, Va + PAGE_SIZE - 8u, got, 16);
  same = (n == 8);
  for (ULONG i = 0; same && i < 8; i++) if (got[i] != Data[PAGE_SIZE - 8u + i]) same = FALSE;
  KCHECK(same && got[8] == 0xCC,
    "RkgPagingGpuRead(Va + 0x%x, 16) across the mapped page: %lu byte(s) (want 8), content match %u, byte after the read "
    "0x%02x (want 0xCC)", PAGE_SIZE - 8u, n, same, got[8]);
  n = RkgPagingGpuRead(walk, Va + PAGE_SIZE, got, 8);
  KCHECK(n == 0, "RkgPagingGpuRead on the unmapped next page: %lu byte(s) (want 0)", n);
  n = RkgPagingGpuRead(walk, Va + 4u, got, 8);
  KCHECK(n == 0, "RkgPagingGpuRead with an unaligned Va (+4): %lu byte(s) (want 0)", n);
  n = RkgPagingGpuRead(walk, Va, got, 4);
  KCHECK(n == 0, "RkgPagingGpuRead with a 4-byte length: %lu byte(s) (want 0)", n);
  RkgPagingGpuReadClose(walk);
  RkgPagingGpuReadClose(NULL);

  PRKG_PROCESS P2 = ProcCreate(Dev, (HANDLE)(ULONG_PTR)0x6601);
  why = NULL;
  walk = RkgPagingGpuReadOpen(P2, &why);
  KCHECK(walk == NULL && why != NULL && strcmp(why, "unknown root page table") == 0,
    "RkgPagingGpuReadOpen without a root table: walk %p (want NULL), why '%s' (want 'unknown root page table')", walk,
    why ? why : "(null)");

  RkgDxgkDestroyProcess(Dev, (HANDLE)P2);
  RkgDxgkDestroyProcess(Dev, (HANDLE)P);
  PtFree(&data);
  PtFree(&leaf);
  PtFree(&l1);
  PtFree(&l2);
  PtFree(&root);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

static D3DKMT_HANDLE g_FakeDxgHandle;
static HANDLE        g_FakeKmdAlloc;
static ULONG         g_FakeAcq, g_FakeRel, g_FakeBad;

static PVOID APIENTRY CALLBACK FakeAcquireHandleData(IN_CONST_PDXGKARGCB_GETHANDLEDATA Q, PDXGKARG_RELEASE_HANDLE Rel)
{
  g_FakeAcq++;
  if (Q == NULL || Q->Type != DXGK_HANDLE_ALLOCATION || Q->Flags.DeviceSpecific != 0) g_FakeBad++;
  if (Rel != NULL) *Rel = (PVOID)(ULONG_PTR)0x5A5A;
  return (Q != NULL && Q->hObject == g_FakeDxgHandle) ? g_FakeKmdAlloc : NULL;
}

static VOID APIENTRY CALLBACK FakeReleaseHandleData(IN_CONST_DXGKARGCB_RELEASEHANDLEDATA Rel)
{
  g_FakeRel++;
  if (Rel.Type != DXGK_HANDLE_ALLOCATION || Rel.ReleaseHandle != (PVOID)(ULONG_PTR)0x5A5A) g_FakeBad++;
}

static VOID TestAllocAcctAndQuery(VOID)
{
  KmdCaseBegin("alloc-acct-query-open");
  PGPU_DEVICE Dev = MemDevAdd();
  PRKG_PROCESS P = ProcCreate(Dev, (HANDLE)(ULONG_PTR)0x6700);
  Dev->Iface.DxgkCbAcquireHandleData = FakeAcquireHandleData;
  Dev->Iface.DxgkCbReleaseHandleData = FakeReleaseHandleData;
  DXGKARG_CREATEDEVICE cd;
  RtlZeroMemory(&cd, sizeof cd);
  cd.hKmdProcess = (HANDLE)P;
  NTSTATUS st = RkgDxgkCreateDevice(Dev, &cd);
  KCHECK(NT_SUCCESS(st) && cd.hDevice != NULL, "CreateDevice(hKmdProcess %p): status 0x%08lx, hDevice %p", P, st, cd.hDevice);

  LONG c0 = Dev->Diag.AllocCreated, d0 = Dev->Diag.AllocDestroyed, o0 = Dev->Diag.AllocOpened;
  LONG cl0 = Dev->Diag.AllocClosed, fr0 = Dev->Diag.AllocFreed, bad0 = Dev->Diag.AllocBadHandle;
  LONG ron0 = Dev->Diag.AllocResidentOn, roff0 = Dev->Diag.AllocResidentOff;
  LONG pc0 = P->AllocCreated, pd0 = P->AllocDestroyed, po0 = P->AllocOpened, pcl0 = P->AllocClosed;

  // 标准分配（影子表面 1920x1080 A8R8G8B8）：建分配 → 打开 → 打开句柄查询表面描述与驻留 → 销毁（已打开的引用还在）→ 关闭
  D3DKMDT_SHADOWSURFACEDATA sd;
  RtlZeroMemory(&sd, sizeof sd);
  sd.Width = BOARD_SHADOW_W;
  sd.Height = BOARD_SHADOW_H;
  sd.Format = (D3DDDIFORMAT)BOARD_SHADOW_FMT;
  DXGKARG_GETSTANDARDALLOCATIONDRIVERDATA g;
  RtlZeroMemory(&g, sizeof g);
  g.StandardAllocationType = D3DKMDT_STANDARDALLOCATION_SHADOWSURFACE;
  g.pCreateShadowSurfaceData = &sd;
  st = RkgDxgkGetStandardAllocationDriverData(Dev, &g);
  UCHAR *priv = StdBufNew(88);
  g.pAllocationPrivateDriverData = priv;
  g.AllocationPrivateDriverDataSize = 88;
  NTSTATUS st2 = NT_SUCCESS(st) ? RkgDxgkGetStandardAllocationDriverData(Dev, &g) : st;
  KCHECK(NT_SUCCESS(st) && NT_SUCCESS(st2) && sd.Pitch == BOARD_SHADOW_PITCH && g.AllocationPrivateDriverDataSize == STD_PRIV_SIZE,
    "standard shadow private data: size query 0x%08lx, data query 0x%08lx, pitch %u (want %u), size %u (want %u)", st, st2,
    sd.Pitch, BOARD_SHADOW_PITCH, g.AllocationPrivateDriverDataSize, STD_PRIV_SIZE);

  DXGK_ALLOCATIONINFO ai;
  RtlZeroMemory(&ai, sizeof ai);
  ai.pPrivateDriverData = priv;
  ai.PrivateDriverDataSize = STD_PRIV_SIZE;
  ai.Alignment = 0;
  DXGKARG_CREATEALLOCATION ca;
  RtlZeroMemory(&ca, sizeof ca);
  ca.Flags.Resource = 1;
  ca.NumAllocations = 1;
  ca.pAllocationInfo = &ai;
  st = RkgDxgkCreateAllocation(Dev, &ca);
  const ULONG64 WantSize = (ULONG64)BOARD_SHADOW_PITCH * BOARD_SHADOW_H;
  KCHECK(st == STATUS_SUCCESS && ai.hAllocation != NULL && ca.hResource == ai.hAllocation && ai.Size == WantSize &&
         Dev->Diag.AllocCreated == c0 + 1 && P->AllocCreated == pc0 + 1 && Dev->Diag.AllocDestroyed == d0 &&
         P->AllocDestroyed == pd0 && Dev->Diag.AllocOpened == o0 && P->AllocOpened == po0 && Dev->Diag.AllocFreed == fr0,
    "CreateAllocation(standard shadow): status 0x%08lx, hAllocation %p, hResource %p, Size 0x%Ix (want 0x%llx); counts global "
    "created %ld -> %ld, destroyed %ld, opened %ld, freed %ld; process created %ld -> %ld", st, ai.hAllocation, ca.hResource,
    ai.Size, WantSize, c0, Dev->Diag.AllocCreated, Dev->Diag.AllocDestroyed, Dev->Diag.AllocOpened, Dev->Diag.AllocFreed, pc0,
    P->AllocCreated);

  g_FakeDxgHandle = 0x111;
  g_FakeKmdAlloc = ai.hAllocation;
  g_FakeAcq = g_FakeRel = g_FakeBad = 0;
  DXGK_OPENALLOCATIONINFO oi;
  RtlZeroMemory(&oi, sizeof oi);
  oi.hAllocation = 0x111;
  DXGKARG_OPENALLOCATION oa;
  RtlZeroMemory(&oa, sizeof oa);
  oa.NumAllocations = 1;
  oa.pOpenAllocation = &oi;
  oa.Flags.Create = 1;
  st = RkgDxgkOpenAllocation(cd.hDevice, &oa);
  HANDLE hOpen = oi.hDeviceSpecificAllocation;
  KCHECK(st == STATUS_SUCCESS && hOpen != NULL && g_FakeAcq == 1 && g_FakeRel == 1 && g_FakeBad == 0 &&
         Dev->Diag.AllocOpened == o0 + 1 && P->AllocOpened == po0 + 1 && Dev->Diag.AllocFreed == fr0,
    "OpenAllocation: status 0x%08lx, device-specific handle %p, acquire %lu / release %lu / bad %lu (want 1/1/0); opened global "
    "%ld -> %ld, process %ld -> %ld, freed still %ld", st, hOpen, g_FakeAcq, g_FakeRel, g_FakeBad, o0, Dev->Diag.AllocOpened, po0,
    P->AllocOpened, Dev->Diag.AllocFreed);

  RKG_DISP_BLT_ALLOC qi;
  RtlZeroMemory(&qi, sizeof qi);
  st = RkgAllocQueryOpen(hOpen, Dev, &qi);
  KCHECK(st == STATUS_SUCCESS && qi.Width == BOARD_SHADOW_W && qi.Height == BOARD_SHADOW_H &&
         qi.Format == BOARD_SHADOW_FMT && qi.Pitch == BOARD_SHADOW_PITCH &&
         qi.StdType == (ULONG)D3DKMDT_STANDARDALLOCATION_SHADOWSURFACE && qi.Surf == 0 && qi.Layout == 0 &&
         qi.Size == (ULONG64)ai.Size && qi.PreferredSeg == ai.PreferredSegment.SegmentId0 &&
         qi.SegSet == ai.SupportedReadSegmentSet && qi.Resident == 0 && qi.ResSeg == 0 && qi.ResAddr == 0 &&
         qi.Destroyed == 0 && qi.Stereo == 0 && qi.RightOffset == 0,
    "RkgAllocQueryOpen: status 0x%08lx, %ux%u fmt %u pitch %u std %u surf %u layout %u size 0x%llx (want %ux%u fmt %u pitch %u "
    "std %u, 0, 0, size 0x%Ix), seg %u set 0x%x (want %u/0x%x), resident %ld res %u@0x%llx, destroyed %ld stereo %u right 0x%llx",
    st, qi.Width, qi.Height, qi.Format, qi.Pitch, qi.StdType, qi.Surf, qi.Layout, qi.Size, BOARD_SHADOW_W, BOARD_SHADOW_H,
    BOARD_SHADOW_FMT, BOARD_SHADOW_PITCH, (ULONG)D3DKMDT_STANDARDALLOCATION_SHADOWSURFACE, ai.Size,
    qi.PreferredSeg, qi.SegSet, ai.PreferredSegment.SegmentId0, ai.SupportedReadSegmentSet, qi.Resident, qi.ResSeg, qi.ResAddr,
    qi.Destroyed, qi.Stereo, qi.RightOffset);

  ULONG seg = ai.PreferredSegment.SegmentId0;
  ULONG64 resAddr = 0x1234000ull;
  BOOLEAN ok = RkgAllocNoteResidency(Dev, ai.hAllocation, TRUE, seg, resAddr);
  st = RkgAllocQueryOpen(hOpen, Dev, &qi);
  KCHECK(ok && st == STATUS_SUCCESS && qi.Resident == 1 && qi.ResSeg == seg && qi.ResAddr == resAddr &&
         Dev->Diag.AllocResidentOn == ron0 + 1,
    "after NOTIFY_RESIDENCY(1, seg %u, 0x%llx): note %u, query 0x%08lx, resident %ld (want 1), seg %u, addr 0x%llx, resident-on "
    "count %ld -> %ld", seg, resAddr, ok, st, qi.Resident, qi.ResSeg, qi.ResAddr, ron0, Dev->Diag.AllocResidentOn);
  ok = RkgAllocNoteResidency(Dev, ai.hAllocation, FALSE, seg, resAddr);
  st = RkgAllocQueryOpen(hOpen, Dev, &qi);
  KCHECK(ok && st == STATUS_SUCCESS && qi.Resident == 0 && qi.ResSeg == seg && qi.ResAddr == resAddr &&
         Dev->Diag.AllocResidentOff == roff0 + 1,
    "after NOTIFY_RESIDENCY(0): note %u, query 0x%08lx, resident %ld (want 0), last resident seg %u addr 0x%llx kept, "
    "resident-off count %ld -> %ld", ok, st, qi.Resident, qi.ResSeg, qi.ResAddr, roff0, Dev->Diag.AllocResidentOff);

  // 打开句柄查询的拒收：空句柄、用户地址、分配句柄（不是打开句柄）、全零栈对象、别的适配器、Info 为空
  RKG_DISP_BLT_ALLOC badInfo;
  memset(&badInfo, 0xA5, sizeof badInfo);
  st = RkgAllocQueryOpen(NULL, Dev, &badInfo);
  KCHECK(st == STATUS_INVALID_HANDLE && badInfo.Size == 0 && badInfo.Width == 0 && badInfo.Destroyed == 0,
    "RkgAllocQueryOpen(NULL): status 0x%08lx (want STATUS_INVALID_HANDLE), info zeroed (size %llx width %u destroyed %ld)", st,
    badInfo.Size, badInfo.Width, badInfo.Destroyed);
  memset(&badInfo, 0xA5, sizeof badInfo);
  st = RkgAllocQueryOpen((HANDLE)(ULONG_PTR)0x1234, Dev, &badInfo);
  KCHECK(st == STATUS_INVALID_HANDLE && badInfo.Size == 0,
    "RkgAllocQueryOpen(user address 0x1234): status 0x%08lx (want STATUS_INVALID_HANDLE), info zeroed (size %llx)", st,
    badInfo.Size);
  memset(&badInfo, 0xA5, sizeof badInfo);
  st = RkgAllocQueryOpen(ai.hAllocation, Dev, &badInfo);
  KCHECK(st == STATUS_INVALID_HANDLE && badInfo.Size == 0,
    "RkgAllocQueryOpen(allocation handle, not an open handle): status 0x%08lx (want STATUS_INVALID_HANDLE), info zeroed (size %llx)",
    st, badInfo.Size);
  ULONG64 notOpen[4] = { 0, 0, 0, 0 };
  memset(&badInfo, 0xA5, sizeof badInfo);
  st = RkgAllocQueryOpen((HANDLE)notOpen, Dev, &badInfo);
  KCHECK(st == STATUS_INVALID_HANDLE && badInfo.Size == 0,
    "RkgAllocQueryOpen(zeroed object with a foreign magic): status 0x%08lx (want STATUS_INVALID_HANDLE), info zeroed (size %llx)",
    st, badInfo.Size);
  memset(&badInfo, 0xA5, sizeof badInfo);
  st = RkgAllocQueryOpen(hOpen, (PGPU_DEVICE)(ULONG_PTR)0x12345000, &badInfo);
  KCHECK(st == STATUS_INVALID_HANDLE && badInfo.Size == 0,
    "RkgAllocQueryOpen(open handle of another adapter): status 0x%08lx (want STATUS_INVALID_HANDLE), info zeroed (size %llx)",
    st, badInfo.Size);
  st = RkgAllocQueryOpen(hOpen, Dev, NULL);
  KCHECK(st == STATUS_INVALID_PARAMETER, "RkgAllocQueryOpen(Info = NULL): status 0x%08lx (want STATUS_INVALID_PARAMETER)", st);

  // 销毁分配（打开引用使对象还在，Destroyed 置位）：查询拒收、Freed 还没增、销毁计到归属进程；随后关闭才释放
  HANDLE hAlloc = ai.hAllocation;
  DXGKARG_DESTROYALLOCATION da;
  RtlZeroMemory(&da, sizeof da);
  da.NumAllocations = 1;
  da.pAllocationList = &hAlloc;
  da.hResource = ca.hResource;
  da.Flags.DestroyResource = 1;
  st = RkgDxgkDestroyAllocation(Dev, &da);
  memset(&badInfo, 0xA5, sizeof badInfo);
  NTSTATUS qst = RkgAllocQueryOpen(hOpen, Dev, &badInfo);
  KCHECK(st == STATUS_SUCCESS && qst == STATUS_INVALID_HANDLE && badInfo.Size == 0 &&
         Dev->Diag.AllocDestroyed == d0 + 1 && P->AllocDestroyed == pd0 + 1 && Dev->Diag.AllocFreed == fr0 &&
         Dev->Diag.AllocCreated == c0 + 1,
    "DestroyAllocation while opened: status 0x%08lx, QueryOpen on the still-open handle 0x%08lx (want INVALID_HANDLE) with info "
    "zeroed (size %llx); destroyed global %ld -> %ld, process %ld -> %ld; freed %ld (want unchanged while the open reference "
    "holds it)", st, qst, badInfo.Size, d0, Dev->Diag.AllocDestroyed, pd0, P->AllocDestroyed, Dev->Diag.AllocFreed);

  HANDLE closeList[1] = { hOpen };
  DXGKARG_CLOSEALLOCATION cl;
  RtlZeroMemory(&cl, sizeof cl);
  cl.NumAllocations = 1;
  cl.pOpenHandleList = closeList;
  st = RkgDxgkCloseAllocation(cd.hDevice, &cl);
  KCHECK(st == STATUS_SUCCESS && Dev->Diag.AllocClosed == cl0 + 1 && P->AllocClosed == pcl0 + 1 &&
         Dev->Diag.AllocFreed == fr0 + 1 && Dev->Diag.AllocOpened == o0 + 1 && Dev->Diag.AllocDestroyed == d0 + 1 &&
         P->AllocOpened == po0 + 1 && P->AllocDestroyed == pd0 + 1,
    "CloseAllocation: status 0x%08lx, closed global %ld -> %ld, process %ld -> %ld, freed %ld -> %ld (want +1 each: the "
    "allocation is now destroyed, closed, created and opened in step)", st, cl0, Dev->Diag.AllocClosed, pcl0, P->AllocClosed,
    fr0, Dev->Diag.AllocFreed);

  // 坏句柄：Open 的 dxg 句柄取不到（回调回 NULL）→ INVALID_PARAMETER、bad_handle +1；Close/Destroy 的坏句柄 → SUCCESS、bad_handle +1
  LONG bad1 = Dev->Diag.AllocBadHandle, op1 = Dev->Diag.AllocOpened, cl1 = Dev->Diag.AllocClosed;
  g_FakeDxgHandle = 0x222;
  g_FakeKmdAlloc = NULL;
  g_FakeAcq = g_FakeRel = g_FakeBad = 0;
  DXGK_OPENALLOCATIONINFO bi;
  RtlZeroMemory(&bi, sizeof bi);
  bi.hAllocation = 0x222;
  DXGKARG_OPENALLOCATION bo;
  RtlZeroMemory(&bo, sizeof bo);
  bo.NumAllocations = 1;
  bo.pOpenAllocation = &bi;
  st = RkgDxgkOpenAllocation(cd.hDevice, &bo);
  KCHECK(st == STATUS_INVALID_PARAMETER && bi.hDeviceSpecificAllocation == NULL && Dev->Diag.AllocBadHandle == bad1 + 1 &&
         Dev->Diag.AllocOpened == op1 && g_FakeAcq == 1 && g_FakeRel == 1 && g_FakeBad == 0,
    "OpenAllocation with an unknown dxg handle: status 0x%08lx (want STATUS_INVALID_PARAMETER), out handle %p (want NULL), "
    "bad_handle %ld -> %ld, opened %ld (unchanged), acquire/release %lu/%lu bad %lu", st, bi.hDeviceSpecificAllocation, bad1,
    Dev->Diag.AllocBadHandle, Dev->Diag.AllocOpened, g_FakeAcq, g_FakeRel, g_FakeBad);
  ULONG64 badOpenObj[4] = { 0, 0, 0, 0 };
  HANDLE badClose[1] = { (HANDLE)badOpenObj };
  DXGKARG_CLOSEALLOCATION bc;
  RtlZeroMemory(&bc, sizeof bc);
  bc.NumAllocations = 1;
  bc.pOpenHandleList = badClose;
  st = RkgDxgkCloseAllocation(cd.hDevice, &bc);
  KCHECK(st == STATUS_SUCCESS && Dev->Diag.AllocBadHandle == bad1 + 2 && Dev->Diag.AllocClosed == cl1,
    "CloseAllocation with a bad handle: status 0x%08lx (want SUCCESS), bad_handle %ld (want %ld), closed %ld (unchanged)", st,
    Dev->Diag.AllocBadHandle, bad1 + 2, Dev->Diag.AllocClosed);
  ULONG64 badAllocObj[4] = { 0, 0, 0, 0 };
  HANDLE badDestroy[1] = { (HANDLE)badAllocObj };
  DXGKARG_DESTROYALLOCATION bd;
  RtlZeroMemory(&bd, sizeof bd);
  bd.NumAllocations = 1;
  bd.pAllocationList = badDestroy;
  st = RkgDxgkDestroyAllocation(Dev, &bd);
  KCHECK(st == STATUS_SUCCESS && Dev->Diag.AllocBadHandle == bad1 + 3 && Dev->Diag.AllocDestroyed == d0 + 1,
    "DestroyAllocation with a bad handle: status 0x%08lx (want SUCCESS), bad_handle %ld (want %ld), destroyed %ld (unchanged)", st,
    Dev->Diag.AllocBadHandle, bad1 + 3, Dev->Diag.AllocDestroyed);

  // 关闭设备：此后 CreateAllocation 查不到调用方进程（Dev->DevList 空）→ 不记归属进程；销毁时也不计进程、全局照计且写原因
  st = RkgDxgkDestroyDevice(cd.hDevice);
  KCHECK(st == STATUS_SUCCESS, "DestroyDevice: status 0x%08lx", st);
  RKG_ALLOC_PRIV2 p2;
  RtlZeroMemory(&p2, sizeof p2);
  p2.Base.Magic = RKG_ALLOC_PRIV_MAGIC;
  p2.Base.Version = RKG_ALLOC_PRIV_VERSION_2;
  p2.Size = 0x2000;
  p2.Alignment = 0;
  DXGK_ALLOCATIONINFO ai2;
  RtlZeroMemory(&ai2, sizeof ai2);
  ai2.pPrivateDriverData = &p2;
  ai2.PrivateDriverDataSize = sizeof p2;
  DXGKARG_CREATEALLOCATION ca2;
  RtlZeroMemory(&ca2, sizeof ca2);
  ca2.NumAllocations = 1;
  ca2.pAllocationInfo = &ai2;
  LONG c1 = Dev->Diag.AllocCreated, dd1 = Dev->Diag.AllocDestroyed, f1 = Dev->Diag.AllocFreed;
  LONG pc1 = P->AllocCreated, pd1 = P->AllocDestroyed;
  st = RkgDxgkCreateAllocation(Dev, &ca2);
  KCHECK(st == STATUS_SUCCESS && ai2.hAllocation != NULL && ai2.Size == 0x2000 && Dev->Diag.AllocCreated == c1 + 1 &&
         P->AllocCreated == pc1,
    "CreateAllocation with no device in Dev->DevList: status 0x%08lx, hAllocation %p, Size 0x%Ix (want 0x2000), global created "
    "%ld -> %ld, process created %ld (want unchanged: no caller process recorded)", st, ai2.hAllocation, ai2.Size, c1,
    Dev->Diag.AllocCreated, P->AllocCreated);
  HANDLE h2 = ai2.hAllocation;
  DXGKARG_DESTROYALLOCATION d2;
  RtlZeroMemory(&d2, sizeof d2);
  d2.NumAllocations = 1;
  d2.pAllocationList = &h2;
  ULONG mark = KmdLogMark();
  st = RkgDxgkDestroyAllocation(Dev, &d2);
  KCHECK(st == STATUS_SUCCESS && Dev->Diag.AllocDestroyed == dd1 + 1 && Dev->Diag.AllocFreed == f1 + 1 &&
         P->AllocDestroyed == pd1 &&
         KmdLogFind(mark, "destroy not counted to a process: no owner recorded at create") != NULL,
    "DestroyAllocation with no owner recorded: status 0x%08lx, global destroyed %ld -> %ld, freed %ld -> %ld, process "
    "destroyed %ld (unchanged), 'destroy not counted to a process: no owner recorded at create' line %s", st, dd1,
    Dev->Diag.AllocDestroyed, f1, Dev->Diag.AllocFreed, P->AllocDestroyed,
    KmdLogFind(mark, "destroy not counted to a process: no owner recorded at create") ? "present" : "missing");

  KCHECK(Dev->Diag.AllocCreated == c0 + 2 && Dev->Diag.AllocDestroyed == d0 + 2 && Dev->Diag.AllocFreed == fr0 + 2 &&
         Dev->Diag.AllocOpened == o0 + 1 && Dev->Diag.AllocClosed == cl0 + 1 && Dev->Diag.AllocBadHandle == bad0 + 3 &&
         P->AllocCreated == pc0 + 1 && P->AllocDestroyed == pd0 + 1 && P->AllocOpened == po0 + 1 && P->AllocClosed == pcl0 + 1,
    "alloc counters over the case: global created +%ld destroyed +%ld freed +%ld opened +%ld closed +%ld bad_handle +%ld; "
    "process created +%ld destroyed +%ld opened +%ld closed +%ld (want +2/+2/+2/+1/+1/+3 and +1/+1/+1/+1)",
    Dev->Diag.AllocCreated - c0, Dev->Diag.AllocDestroyed - d0, Dev->Diag.AllocFreed - fr0, Dev->Diag.AllocOpened - o0,
    Dev->Diag.AllocClosed - cl0, Dev->Diag.AllocBadHandle - bad0, P->AllocCreated - pc0, P->AllocDestroyed - pd0,
    P->AllocOpened - po0, P->AllocClosed - pcl0);

  ExFreePool(priv);
  RkgDxgkDestroyProcess(Dev, (HANDLE)P);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

static VOID TestVopMmuShellState(VOID)
{
  KmdCaseBegin("vopmmu-shell-state");
  PGPU_DEVICE Dev = MemDevAdd();
  PRKG_ENGINE Eng = RkgEng(Dev);
  const ULONG64 WinPage = RKG_VOPMMU_WIN_PHYS & ~(ULONG64)(PAGE_SIZE - 1);
  (VOID)kshim_mmio_add("vopmmu", WinPage, PAGE_SIZE, NULL, NULL, NULL);
  // 泄漏计数是文件静态的累计值、跨设备重启不清零（生产里没有公开的复位入口）：本用例按自己的基线比较，
  //   不把"计数为 0"当成用例顺序的隐式前提
  uint32_t leakBase = RkgVopMmuLeakCount();

  // 1. 窗口没映射时：状态读 0、页目录 PA 0、泄漏计数不动
  RkgVopMmuSetWindow(NULL);
  uint32_t s0 = 0xA5A5A5A5u, s1 = 0xA5A5A5A5u;
  uint32_t live = RkgVopMmuStatusNow(&s0, &s1);
  KCHECK(live == 0u && s0 == 0u && s1 == 0u && RkgVopMmuTableDirPa() == 0u && RkgVopMmuLeakCount() == leakBase,
    "vop_mmu without a window: StatusNow %u (want 0), status outputs 0x%x/0x%x (want 0/0), DirPa 0x%llx (want 0), leaks %u "
    "(want the case baseline %u)", live, s0, s1, RkgVopMmuTableDirPa(), RkgVopMmuLeakCount(), leakBase);

  // 2. 挂窗口（固定地址自映射）：读两组 STATUS 的当前值
  RkgVopMmuCreate();
  kshim_mmio_poke32(RKG_VOPMMU_WIN_PHYS + RKG_VOPMMU_REG_STATUS, 0x00000300u);
  kshim_mmio_poke32(RKG_VOPMMU_WIN_PHYS + RKG_VOPMMU_GROUP_STRIDE + RKG_VOPMMU_REG_STATUS, 0x000000C0u);
  kshim_mmio_poke32(RKG_VOPMMU_WIN_PHYS + RKG_VOPMMU_REG_DTE_ADDR, 0x12345000u);
  kshim_mmio_poke32(RKG_VOPMMU_WIN_PHYS + RKG_VOPMMU_GROUP_STRIDE + RKG_VOPMMU_REG_DTE_ADDR, 0x23456000u);
  kshim_mmio_trace_clear();
  s0 = s1 = 0;
  live = RkgVopMmuStatusNow(&s0, &s1);
  ULONG rd0 = MmioFindRead(RKG_VOPMMU_WIN_PHYS + RKG_VOPMMU_REG_STATUS, 0);
  ULONG rd1 = MmioFindRead(RKG_VOPMMU_WIN_PHYS + RKG_VOPMMU_GROUP_STRIDE + RKG_VOPMMU_REG_STATUS, 0);
  KCHECK(live == 1u && s0 == 0x00000300u && s1 == 0x000000C0u && rd0 != MAXULONG && rd1 != MAXULONG &&
         RkgVopMmuStatusNow(NULL, NULL) == 1u,
    "RkgVopMmuStatusNow with the window mapped: live %u (want 1), grp0 status 0x%08x (want 0x300), grp1 status 0x%08x (want "
    "0xC0), status reads #%ld/#%ld, NULL outputs live %u (want 1)", live, s0, s1,
    (LONG)(rd0 == MAXULONG ? -1 : (LONG)rd0), (LONG)(rd1 == MAXULONG ? -1 : (LONG)rd1), RkgVopMmuStatusNow(NULL, NULL));

  // 3. 中断屏蔽：On = 1 写两组 INT_MASK = 3，On = 0 写 0；两者都落进寄存器
  kshim_mmio_trace_clear();
  RkgVopMmuIrqMask(1);
  ULONG m0 = MmioFindWriteVal(RKG_VOPMMU_WIN_PHYS + RKG_VOPMMU_REG_INT_MASK, RKG_VOPMMU_IRQ_MASK, 0);
  ULONG m1 = MmioFindWriteVal(RKG_VOPMMU_WIN_PHYS + RKG_VOPMMU_GROUP_STRIDE + RKG_VOPMMU_REG_INT_MASK, RKG_VOPMMU_IRQ_MASK, 0);
  KCHECK(m0 != MAXULONG && m1 != MAXULONG &&
         kshim_mmio_peek32(RKG_VOPMMU_WIN_PHYS + RKG_VOPMMU_REG_INT_MASK) == RKG_VOPMMU_IRQ_MASK &&
         kshim_mmio_peek32(RKG_VOPMMU_WIN_PHYS + RKG_VOPMMU_GROUP_STRIDE + RKG_VOPMMU_REG_INT_MASK) == RKG_VOPMMU_IRQ_MASK,
    "RkgVopMmuIrqMask(1): grp0 write #%ld, grp1 write #%ld, INT_MASK registers 0x%x / 0x%x (want 0x%x)", (LONG)(m0 == MAXULONG ? -1 : (LONG)m0),
    (LONG)(m1 == MAXULONG ? -1 : (LONG)m1), kshim_mmio_peek32(RKG_VOPMMU_WIN_PHYS + RKG_VOPMMU_REG_INT_MASK),
    kshim_mmio_peek32(RKG_VOPMMU_WIN_PHYS + RKG_VOPMMU_GROUP_STRIDE + RKG_VOPMMU_REG_INT_MASK), RKG_VOPMMU_IRQ_MASK);
  RKG_VOPMMU_REGS regs;
  RkgVopMmuProbe('I', "mem-vop", 0x00001234u, &regs);
  KCHECK(regs.DteAddr[0] == 0x12345000u && regs.DteAddr[1] == 0x23456000u && regs.Status[0] == 0x00000300u &&
         regs.Status[1] == 0x000000C0u && regs.IntMask[0] == RKG_VOPMMU_IRQ_MASK && regs.IntMask[1] == RKG_VOPMMU_IRQ_MASK,
    "RkgVopMmuProbe reads both groups: dte 0x%x/0x%x, status 0x%x/0x%x, int_mask 0x%x/0x%x (want 0x12345000/0x23456000, "
    "0x300/0xC0, 0x%x/0x%x)", regs.DteAddr[0], regs.DteAddr[1], regs.Status[0], regs.Status[1], regs.IntMask[0],
    regs.IntMask[1], RKG_VOPMMU_IRQ_MASK, RKG_VOPMMU_IRQ_MASK);
  kshim_mmio_trace_clear();
  RkgVopMmuIrqMask(0);
  m0 = MmioFindWriteVal(RKG_VOPMMU_WIN_PHYS + RKG_VOPMMU_REG_INT_MASK, 0u, 0);
  m1 = MmioFindWriteVal(RKG_VOPMMU_WIN_PHYS + RKG_VOPMMU_GROUP_STRIDE + RKG_VOPMMU_REG_INT_MASK, 0u, 0);
  KCHECK(m0 != MAXULONG && m1 != MAXULONG &&
         kshim_mmio_peek32(RKG_VOPMMU_WIN_PHYS + RKG_VOPMMU_REG_INT_MASK) == 0u &&
         kshim_mmio_peek32(RKG_VOPMMU_WIN_PHYS + RKG_VOPMMU_GROUP_STRIDE + RKG_VOPMMU_REG_INT_MASK) == 0u,
    "RkgVopMmuIrqMask(0): grp0 write #%ld, grp1 write #%ld, INT_MASK registers 0x%x / 0x%x (want 0)",
    (LONG)(m0 == MAXULONG ? -1 : (LONG)m0), (LONG)(m1 == MAXULONG ? -1 : (LONG)m1),
    kshim_mmio_peek32(RKG_VOPMMU_WIN_PHYS + RKG_VOPMMU_REG_INT_MASK),
    kshim_mmio_peek32(RKG_VOPMMU_WIN_PHYS + RKG_VOPMMU_GROUP_STRIDE + RKG_VOPMMU_REG_INT_MASK));

  // 4. 建表：RkgVopMmuTableDirPa 与表页缓存里的目录页 PA、它的 CPU 映射换算一致；光圈未映射页的页表项经公开的
  //    RkgVopMmuAperturePte 读回后指向一张从表页缓存分配、全零的驱动哑页（ScanCheck 也按哑页拒绝）
  ULONG outBase = kshim_mem_outstanding();
  uint32_t b = RkgVopMmuTableBuild(Eng, BOARD_FW_SCAN_PA, BOARD_FW_SCAN_LEN);
  ULONG64 dirPa = RkgVopMmuTableDirPa();
  BOOLEAN dirInCache = FALSE, dirMatches = FALSE;
  for (ULONG i = 0; i < TP_MAX; i++) {
    if (g_Tp[i].Mdl != NULL && g_Tp[i].Pa == dirPa) {
      dirInCache = TRUE;
      dirMatches = ((ULONG64)MmGetPhysicalAddress((PVOID)g_Tp[i].Cpu).QuadPart == dirPa);
      break;
    }
  }
  RKG_VOPMMU_APTE dummyAp;
  RtlZeroMemory(&dummyAp, sizeof dummyAp);
  uint32_t dummySt = RkgVopMmuAperturePte(0x103u, &dummyAp);
  ULONG64 dummyPa = RkgVidMmuEntPa(dummyAp.Ent);
  BOOLEAN dummyInCache = FALSE, dummyZero = FALSE;
  if (dummySt == RKG_VOPMMU_APTE_DUMMY && dummyPa != 0u && dummyPa != dirPa) {
    for (ULONG i = 0; i < TP_MAX; i++) {
      if (g_Tp[i].Mdl != NULL && g_Tp[i].Pa == dummyPa) {
        dummyInCache = ((ULONG64)MmGetPhysicalAddress((PVOID)g_Tp[i].Cpu).QuadPart == dummyPa);
        dummyZero = TRUE;
        for (ULONG j = 0; j < PAGE_SIZE; j++) {
          if (g_Tp[i].Cpu[j] != 0) { dummyZero = FALSE; break; }
        }
        break;
      }
    }
  }
  uint32_t dummyScan = RkgVopMmuScanCheck(0x40000000ull + (0x103ull << 12), PAGE_SIZE);
  KCHECK(b == RKG_VOPMMU_BUILD_OK && dirPa != 0u && (dirPa & (RKG_VOPMMU_PAGE_SIZE - 1u)) == 0u && dirInCache && dirMatches &&
         dummySt == RKG_VOPMMU_APTE_DUMMY && dummyPa != 0u && dirPa != dummyPa && dummyInCache && dummyZero &&
         dummyScan == RKG_VOPMMU_SCAN_DUMMY,
    "RkgVopMmuTableBuild: result %u, directory PA 0x%llx (in table cache %u, its CPU mapping translates to it %u), dummy PA "
    "0x%llx (AperturePte result %u, in table cache %u, zeroed %u, ScanCheck %u; want non-zero, different, dummy/1/1/dummy)",
    b, dirPa, dirInCache, dirMatches, dummyPa, dummySt, dummyInCache, dummyZero, dummyScan);

  // 5. 自分配 / 自释放：释放后自取的页与系统映射全部归还（第一次会把目录项 1 的页表页挂上，此后多 2 块直到拆表）、
  //    可再次分配同一 IOVA、泄漏计数为 0、光圈映射计数不变
  RKG_VOPMMU_AP_STATS as0;
  RkgVopMmuApStats(&as0);
  ULONG outBeforeSelf = kshim_mem_outstanding();
  PVOID va = NULL;
  uint32_t ok = RkgVopMmuSelfAlloc(RKG_VOPMMU_CURSOR_BASE, RKG_VOPMMU_CURSOR_SIZE, &va);
  ULONG outAlloc = kshim_mem_outstanding();
  KCHECK(ok == 1u && va != NULL && outAlloc > outBeforeSelf && RkgVopMmuLeakCount() == leakBase,
    "RkgVopMmuSelfAlloc(cursor 0x%x, 0x%x): ok %u, va %p, blocks %lu -> %lu (want allocated), leaks %u (want the case "
    "baseline %u)", RKG_VOPMMU_CURSOR_BASE, RKG_VOPMMU_CURSOR_SIZE, ok, va, outBeforeSelf, outAlloc, RkgVopMmuLeakCount(),
    leakBase);
  RkgVopMmuSelfFree(RKG_VOPMMU_CURSOR_BASE);
  ULONG outSelfBase = kshim_mem_outstanding();
  // 目录项 1（自管区 0x00400000 所在 4 MiB 段）的页表页由本次自分配按需挂上，占 2 块（页 + MDL），拆表时归还
  KCHECK(outSelfBase == outBeforeSelf + 2 && RkgVopMmuLeakCount() == leakBase,
    "RkgVopMmuSelfFree(cursor): blocks %lu (want %lu = %lu before + 2 for the page table page attached for directory entry 1), "
    "self pages and mapping returned, leaks %u (want the case baseline %u)", outSelfBase, outBeforeSelf + 2, outBeforeSelf,
    RkgVopMmuLeakCount(), leakBase);
  va = NULL;
  ok = RkgVopMmuSelfAlloc(RKG_VOPMMU_CURSOR_BASE, RKG_VOPMMU_CURSOR_SIZE, &va);
  KCHECK(ok == 1u && va != NULL, "RkgVopMmuSelfAlloc reuses the freed cursor segment after SelfFree: ok %u, va %p (want 1, non-NULL)",
    ok, va);
  RkgVopMmuSelfFree(RKG_VOPMMU_CURSOR_BASE);
  RkgVopMmuSelfFree(RKG_VOPMMU_CURSOR_BASE);          // 幂等
  RkgVopMmuSelfFree(0u);                              // 空 IOVA
  RkgVopMmuSelfFree(RKG_VOPMMU_LUT0_IOVA);            // 没有取过的段
  KCHECK(kshim_mem_outstanding() == outSelfBase && RkgVopMmuLeakCount() == leakBase,
    "after freeing the cursor twice and freeing unknown IOVAs: blocks %lu (want %lu, no growth), leaks %u (want the case "
    "baseline %u)", kshim_mem_outstanding(), outSelfBase, RkgVopMmuLeakCount(), leakBase);

  RkgVopMmuTableTearDown(Eng);
  RKG_VOPMMU_AP_STATS as;
  memset(&as, 0xA5, sizeof as);
  RkgVopMmuApStats(&as);
  KCHECK(RkgVopMmuTableDirPa() == 0u && RkgVopMmuLeakCount() == leakBase && kshim_mem_outstanding() == outBase &&
         as.MapOps == as0.MapOps && as.MapPages == as0.MapPages && as.UnmapOps == as0.UnmapOps &&
         as.UnmapPages == as0.UnmapPages && as.Zaps == as0.Zaps && as.ZapPending == 0,
    "after RkgVopMmuTableTearDown: DirPa 0x%llx (want 0), leaks %u (want the case baseline %u), blocks %lu (want %lu), aperture "
    "stats map %llu/%llu unmap %llu/%llu zaps %llu pending %u (want unchanged %llu/%llu %llu/%llu %llu and pending 0)",
    RkgVopMmuTableDirPa(), RkgVopMmuLeakCount(), leakBase, kshim_mem_outstanding(), outBase, as.MapOps, as.MapPages,
    as.UnmapOps, as.UnmapPages, as.Zaps, as.ZapPending, as0.MapOps, as0.MapPages, as0.UnmapOps, as0.UnmapPages, as0.Zaps);

  RkgVopMmuDestroy();
  RkgVopMmuSetWindow(NULL);
  s0 = s1 = 0xA5A5A5A5u;
  live = RkgVopMmuStatusNow(&s0, &s1);
  KCHECK(live == 0u && s0 == 0u && s1 == 0u,
    "after RkgVopMmuDestroy: StatusNow %u (want 0), outputs 0x%x/0x%x (want 0/0)", live, s0, s1);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// =====================================================================================================================
// 12. mmu.c：AS0 页表、启用/停用/挂起与 AS_DUMP（kshim 假 MMIO + 假连续池）
// =====================================================================================================================
#define MMU_POOL_PA     0x10000000ull      // 假连续池的物理基址（4 KiB 对齐、< 2^40）
#define MMU_POOL_PAGES  64u
#define MMU_MAP_VA      0x0000000012345000ull
#define MMU_MAP_PAGES   2u

static VOID MmioPoke64(ULONG64 Pa, ULONG64 V)
{
  kshim_mmio_poke32(Pa, (ULONG)V);
  kshim_mmio_poke32(Pa + 4u, (ULONG)(V >> 32));
}

// 假连续池里第 TablePa 页的第 Idx 个 64 位项（表页由 GpuPoolAllocPages 顺序分配，CPU 侧就是 Pool 缓冲区）。
static ULONG64 PoolEntry(PUCHAR Pool, ULONG64 TablePa, ULONG Idx)
{
  return ((volatile ULONG64 *)(Pool + (ULONG_PTR)(TablePa - MMU_POOL_PA)))[Idx];
}

static ULONG PtIdx(ULONG64 Va, ULONG Level)
{
  return (ULONG)((Va >> (39u - 9u * Level)) & (MCUPT_ENTRIES - 1u));
}

static VOID TestMmuAs0Lifecycle(VOID)
{
  KmdCaseBegin("mmu-as0-lifecycle");
  PGPU_DEVICE Dev = MemDevAdd();
  PRKG_ENGINE Eng = RkgEng(Dev);
  (VOID)GpuWinAdd(Dev);
  Dev->HwOn = TRUE;
  Dev->HwState = RK3588GPU_HW_FW_RUNNING;
  Eng->State = RKGPU_ENGINE_READY;
  Eng->GpuInfo.as_present = (uint32_t)GPU_EXPECT_AS_PRESENT;
  PUCHAR Pool = (PUCHAR)ExAllocatePool2(POOL_FLAG_NON_PAGED, (SIZE_T)MMU_POOL_PAGES * PAGE_SIZE, RKG_POOL_TAG);
  KCHECK(Pool != NULL, "the fake contiguous pool buffer (%u pages) is allocated: %p", MMU_POOL_PAGES, Pool);
  if (Pool != NULL) {
    RtlZeroMemory(Pool, (SIZE_T)MMU_POOL_PAGES * PAGE_SIZE);
  }
  const ULONG64 RawPa = GPU_MMIO_PHYS + GPU_INT_BASE + INT_RAWSTAT;
  const ULONG64 CmdPa = GPU_MMIO_PHYS + GPU_CMD;
  const ULONG64 As0Cmd = GPU_MMIO_PHYS + AS_COMMAND(0);

  // 1. 没有连续池：GpuPtAllocTable 分配失败 → McuPtInit 回 NOMEM → GpuPtStatus 给 STATUS_INSUFFICIENT_RESOURCES
  RtlZeroMemory(&Dev->Pool, sizeof Dev->Pool);
  NTSTATUS st = GpuMmuInit(Dev);
  KCHECK(st == STATUS_INSUFFICIENT_RESOURCES && Dev->Mmu.Built == FALSE && Dev->Mmu.As0Enabled == FALSE &&
         Dev->Mmu.Pt.RootPa == 0ull && Dev->Mmu.Pt.Root == CSF_NULL && Dev->Mmu.Pt.TablePages == 0u,
    "GpuMmuInit without a pool: status 0x%08lx (want STATUS_INSUFFICIENT_RESOURCES), Built %u (want 0), As0Enabled %u (want 0), "
    "root pa 0x%llx (want 0), root %p (want NULL), table pages %u (want 0)", st, Dev->Mmu.Built, Dev->Mmu.As0Enabled,
    Dev->Mmu.Pt.RootPa, (PVOID)Dev->Mmu.Pt.Root, Dev->Mmu.Pt.TablePages);

  // 2. 装上假连续池：GpuMmuInit 建根表（GpuPtAllocTable 取池第一页）
  Dev->Pool.Va = Pool;
  Dev->Pool.Pa = MMU_POOL_PA;
  Dev->Pool.Size = (ULONG)MMU_POOL_PAGES * PAGE_SIZE;
  Dev->Pool.Used = 0;
  Dev->Pool.WriteCombine = TRUE;
  st = GpuMmuInit(Dev);
  ULONG64 RootPa = Dev->Mmu.Pt.RootPa;
  KCHECK(st == STATUS_SUCCESS && Dev->Mmu.Built == TRUE && Dev->Mmu.As0Enabled == FALSE && RootPa == MMU_POOL_PA &&
         Dev->Mmu.Pt.TablePages == 1u && Dev->Mmu.Pt.PagesMapped == 0u && Dev->Pool.Used == (ULONG)PAGE_SIZE,
    "GpuMmuInit: status 0x%08lx (want 0), Built %u, As0Enabled %u (want 0), root pa 0x%llx (want the pool base 0x%llx), "
    "table pages %u (want 1), pages mapped %u (want 0), pool used 0x%x (want 0x1000)", st, Dev->Mmu.Built,
    Dev->Mmu.As0Enabled, RootPa, MMU_POOL_PA, Dev->Mmu.Pt.TablePages, Dev->Mmu.Pt.PagesMapped, Dev->Pool.Used);

  // 3. GpuMmuMap：两页写进 L3 叶表，中间三级各取一页（池里顺序分），表项 = Attr | PA
  const ULONG64 MapPa = MMU_POOL_PA + 0x8000ull;
  const CSF_U64 Attr = McuPtAttr(0u, 0u, 1u);
  st = GpuMmuMap(Dev, MMU_MAP_VA, MapPa, (ULONG)MMU_MAP_PAGES * PAGE_SIZE, Attr);
  CSF_U64 Desc[MCUPT_LEVELS];
  CSF_U32 Levels = 0u;
  CSF_U64 WalkPa = 0ull;
  int rc = McuPtWalk(&Dev->Mmu.Pt, MMU_MAP_VA, Desc, &Levels, &WalkPa);
  BOOLEAN tblOk = TRUE;
  for (ULONG L = 0u; L < MCUPT_LEVELS - 1u; L++) {
    ULONG64 Pa = Desc[L] & MCUPT_PA_MASK;
    if ((Desc[L] & MCUPT_DESC_TYPE_MASK) != MCUPT_DESC_TABLE || Pa < MMU_POOL_PA ||
        Pa >= MMU_POOL_PA + (ULONG64)MMU_POOL_PAGES * PAGE_SIZE || (Pa & (MCUPT_PAGE_SIZE - 1u)) != 0ull) {
      tblOk = FALSE;
    }
  }
  ULONG64 L3Pa = Desc[MCUPT_LEVELS - 2u] & MCUPT_PA_MASK;
  ULONG64 Leaf0 = PoolEntry(Pool, L3Pa, PtIdx(MMU_MAP_VA, MCUPT_LEVELS - 1u));
  ULONG64 Leaf1 = PoolEntry(Pool, L3Pa, PtIdx(MMU_MAP_VA + PAGE_SIZE, MCUPT_LEVELS - 1u));
  ULONG64 RootEnt = PoolEntry(Pool, RootPa, PtIdx(MMU_MAP_VA, 0u));
  KCHECK(st == STATUS_SUCCESS && rc == MCUPT_OK && Levels == MCUPT_LEVELS && WalkPa == MapPa && tblOk &&
         Desc[MCUPT_LEVELS - 1u] == (Attr | (MapPa & MCUPT_PA_MASK)) && RootEnt == Desc[0] &&
         Leaf0 == (Attr | (MapPa & MCUPT_PA_MASK)) && Leaf1 == (Attr | ((MapPa + PAGE_SIZE) & MCUPT_PA_MASK)) &&
         Dev->Mmu.Pt.TablePages == 4u && Dev->Mmu.Pt.PagesMapped == 2u && Dev->Pool.Used == 4u * (ULONG)PAGE_SIZE,
    "GpuMmuMap two pages: status 0x%08lx, walk rc %d levels %u pa 0x%llx (want OK/4/0x%llx), tables ok %u, L3 0x%llx, "
    "leaf0 0x%llx leaf1 0x%llx root 0x%llx (want 0x%llx/0x%llx/0x%llx), table pages %u (want 4), pages mapped %u (want 2), "
    "pool used 0x%x (want 0x4000)", st, rc, Levels, WalkPa, MapPa, tblOk, Desc[MCUPT_LEVELS - 1u], Leaf0, Leaf1, RootEnt,
    Desc[0], Leaf0, Leaf1, Dev->Mmu.Pt.TablePages, Dev->Mmu.Pt.PagesMapped, Dev->Pool.Used);

  // 4. 拒绝路径：重复映射（BUSY）、未对齐、属性缺描述符位、VA 越过 2^48
  NTSTATUS busy = GpuMmuMap(Dev, MMU_MAP_VA, MapPa + 0x4000ull, PAGE_SIZE, Attr);
  NTSTATUS align = GpuMmuMap(Dev, MMU_MAP_VA + PAGE_SIZE + 1ull, MapPa, PAGE_SIZE, Attr);
  NTSTATUS badattr = GpuMmuMap(Dev, MMU_MAP_VA + 0x2000ull, MapPa, PAGE_SIZE, 0ull);
  NTSTATUS range = GpuMmuMap(Dev, MMU_MAP_VA + 0x2000ull, 1ull << 40, PAGE_SIZE, Attr);
  KCHECK(busy == STATUS_CONFLICTING_ADDRESSES && align == STATUS_INVALID_PARAMETER && badattr == STATUS_INVALID_PARAMETER &&
         range == STATUS_INVALID_PARAMETER && Dev->Mmu.Pt.PagesMapped == 2u,
    "GpuMmuMap refusals: duplicate 0x%08lx (want STATUS_CONFLICTING_ADDRESSES), unaligned 0x%08lx, attr without the page "
    "descriptor bits 0x%08lx, pa 2^40 0x%08lx (want STATUS_INVALID_PARAMETER), pages mapped %u (want 2)", busy, align, badattr,
    range, Dev->Mmu.Pt.PagesMapped);

  // 5. GpuAs0Enable：TRANSTAB/MEMATTR/TRANSCFG 写进 AS0 寄存器并跟一条 UPDATE（GpuPtStatus 与表内容的来源）
  kshim_mmio_trace_clear();
  NTSTATUS es = GpuAs0Enable(Dev);
  KCHECK(es == STATUS_SUCCESS && Dev->Mmu.As0Enabled == TRUE && GpuRegIs64(AS_TRANSTAB(0), RootPa) &&
         GpuRegIs64(AS_MEMATTR(0), MCUPT_MEMATTR) && GpuRegIs64(AS_TRANSCFG(0), MCUPT_TRANSCFG) &&
         GpuRegIs32(AS_COMMAND(0), AS_COMMAND_UPDATE),
    "GpuAs0Enable: status 0x%08lx (want 0), As0Enabled %u (want 1), TRANSTAB 0x%08x%08x, MEMATTR 0x%08x%08x, "
    "TRANSCFG 0x%08x%08x (want 0x%08x%08x/0x%08x%08x/0x%08x%08x), AS_COMMAND 0x%x (want UPDATE)",
    es, Dev->Mmu.As0Enabled, kshim_mmio_peek32(GPU_MMIO_PHYS + AS_TRANSTAB(0) + 4u),
    kshim_mmio_peek32(GPU_MMIO_PHYS + AS_TRANSTAB(0)), kshim_mmio_peek32(GPU_MMIO_PHYS + AS_MEMATTR(0) + 4u),
    kshim_mmio_peek32(GPU_MMIO_PHYS + AS_MEMATTR(0)), kshim_mmio_peek32(GPU_MMIO_PHYS + AS_TRANSCFG(0) + 4u),
    kshim_mmio_peek32(GPU_MMIO_PHYS + AS_TRANSCFG(0)), (ULONG)(RootPa >> 32), (ULONG)RootPa,
    (ULONG)(MCUPT_MEMATTR >> 32), (ULONG)(MCUPT_MEMATTR & 0xFFFFFFFFull), (ULONG)(MCUPT_TRANSCFG >> 32),
    (ULONG)(MCUPT_TRANSCFG & 0xFFFFFFFFull),
    kshim_mmio_peek32(GPU_MMIO_PHYS + AS_COMMAND(0)));

  // 6. GpuAs0Disable：清完成位 → TRANSTAB/MEMATTR = 0、TRANSCFG = UNMAPPED → UPDATE → 清缓存
  kshim_mmio_poke32(RawPa, GPU_IRQ_CLEAN_CACHES_COMPLETED);
  kshim_mmio_trace_clear();
  BOOLEAN unmapped = FALSE;
  NTSTATUS ds = GpuAs0Disable(Dev, &unmapped);
  ULONG clr = MmioFindWriteVal(GPU_MMIO_PHYS + GPU_INT_BASE + INT_CLEAR, GPU_IRQ_CLEAN_CACHES_COMPLETED, 0u);
  ULONG upd = MmioFindWriteVal(As0Cmd, AS_COMMAND_UPDATE, 0u);
  ULONG fl = (upd != MAXULONG) ? MmioFindWriteVal(CmdPa, GPU_FLUSH_CLEAN_INV, upd) : MAXULONG;
  KCHECK(ds == STATUS_SUCCESS && unmapped == TRUE && Dev->Mmu.As0Enabled == FALSE && GpuRegIs64(AS_TRANSTAB(0), 0ull) &&
         GpuRegIs64(AS_MEMATTR(0), 0ull) && GpuRegIs64(AS_TRANSCFG(0), MCUPT_TRANSCFG_UNMAPPED) && clr != MAXULONG &&
         upd != MAXULONG && fl != MAXULONG && upd < clr && clr < fl,
    "GpuAs0Disable: status 0x%08lx (want 0), Unmapped %u (want 1), As0Enabled %u (want 0), TRANSTAB 0x%08x MEMATTR 0x%08x "
    "TRANSCFG 0x%08x (want 0/0/0x%08x); UPDATE #%ld < clear #%ld < GPU_CMD flush #%ld (want all present, in order)", ds,
    unmapped, Dev->Mmu.As0Enabled, kshim_mmio_peek32(GPU_MMIO_PHYS + AS_TRANSTAB(0)), kshim_mmio_peek32(GPU_MMIO_PHYS + AS_MEMATTR(0)),
    kshim_mmio_peek32(GPU_MMIO_PHYS + AS_TRANSCFG(0)), (ULONG)MCUPT_TRANSCFG_UNMAPPED,
    (LONG)(upd == MAXULONG ? -1 : (LONG)upd), (LONG)(clr == MAXULONG ? -1 : (LONG)clr), (LONG)(fl == MAXULONG ? -1 : (LONG)fl));

  // 7. Unmapped 出参可为 NULL；停用之后再启用、再停用 NULL 路径同样落到寄存器
  es = GpuAs0Enable(Dev);
  kshim_mmio_poke32(RawPa, GPU_IRQ_CLEAN_CACHES_COMPLETED);
  NTSTATUS ds2 = GpuAs0Disable(Dev, NULL);
  KCHECK(es == STATUS_SUCCESS && ds2 == STATUS_SUCCESS && Dev->Mmu.As0Enabled == FALSE &&
         GpuRegIs64(AS_TRANSCFG(0), MCUPT_TRANSCFG_UNMAPPED),
    "enable then GpuAs0Disable(NULL): enable 0x%08lx, disable 0x%08lx (want 0/0), As0Enabled %u (want 0), TRANSCFG 0x%llx",
    es, ds2, Dev->Mmu.As0Enabled, kshim_mmio_peek32(GPU_MMIO_PHYS + AS_TRANSCFG(0)));

  // 8. GpuMmuSuspend：固件装好（FW_LOADED）时即便 As0Enabled 为 0 也停用一次；之后 MMU 屏蔽写 0
  Dev->HwState = RK3588GPU_HW_FW_LOADED;
  GpuSetMask(Dev, RK3588GPU_IRQ_MMU, 0x3u);
  kshim_mmio_poke32(RawPa, GPU_IRQ_CLEAN_CACHES_COMPLETED);
  kshim_mmio_trace_clear();
  NTSTATUS ss = GpuMmuSuspend(Dev);
  KCHECK(ss == STATUS_SUCCESS && Dev->Mmu.As0Enabled == FALSE && GpuRegIs64(AS_TRANSCFG(0), MCUPT_TRANSCFG_UNMAPPED) &&
         Dev->Irq[RK3588GPU_IRQ_MMU].Info.Mask == 0 && MmioFindWrite(GPU_MMIO_PHYS + MMU_INT_BASE + INT_MASK, 0u) != MAXULONG,
    "GpuMmuSuspend with FW_LOADED: status 0x%08lx (want 0), As0Enabled %u (want 0), TRANSCFG 0x%llx (want 0x%llx), MMU mask "
    "0x%lx (want 0), INT_MASK register 0x%x (want 0)", ss, Dev->Mmu.As0Enabled,
    kshim_mmio_peek32(GPU_MMIO_PHYS + AS_TRANSCFG(0)), MCUPT_TRANSCFG_UNMAPPED, Dev->Irq[RK3588GPU_IRQ_MMU].Info.Mask,
    kshim_mmio_peek32(GPU_MMIO_PHYS + MMU_INT_BASE + INT_MASK));

  // 9. 引擎运行且 AS0 没启用：不停用（一个 AS 寄存器都不写），只写屏蔽 0
  Dev->HwState = RK3588GPU_HW_FW_RUNNING;
  GpuSetMask(Dev, RK3588GPU_IRQ_MMU, 0x3u);
  kshim_mmio_trace_clear();
  ss = GpuMmuSuspend(Dev);
  ULONG asWrites = MmioCountWriteVal(As0Cmd, AS_COMMAND_UPDATE) + MmioCountWriteVal(GPU_MMIO_PHYS + AS_TRANSTAB(0), 0ull) +
                   MmioCountWriteVal(GPU_MMIO_PHYS + AS_TRANSTAB(0) + 4u, 0ull);
  KCHECK(ss == STATUS_SUCCESS && Dev->Mmu.As0Enabled == FALSE && asWrites == 0u &&
         Dev->Irq[RK3588GPU_IRQ_MMU].Info.Mask == 0 && MmioFindWrite(GPU_MMIO_PHYS + MMU_INT_BASE + INT_MASK, 0u) != MAXULONG,
    "GpuMmuSuspend with a running engine and AS0 off: status 0x%08lx, As0Enabled %u (want 0), AS register writes %lu (want 0), "
    "MMU mask 0x%lx (want 0), INT_MASK 0x%x", ss, Dev->Mmu.As0Enabled, asWrites,
    Dev->Irq[RK3588GPU_IRQ_MMU].Info.Mask, kshim_mmio_peek32(GPU_MMIO_PHYS + MMU_INT_BASE + INT_MASK));

  // 10. GpuQueryAsDump：11 个寄存器原样读出，WALK 走的是 AS0 的 CPU 侧页表
  const ULONG DAs = 1u;
  MmioPoke64(GPU_MMIO_PHYS + AS_TRANSTAB(DAs), 0x0000000A12345000ull);
  MmioPoke64(GPU_MMIO_PHYS + AS_MEMATTR(DAs), 0x000000004C4C4C4Cull);
  MmioPoke64(GPU_MMIO_PHYS + AS_LOCKADDR(DAs), 0x000000000001AB00ull);
  MmioPoke64(GPU_MMIO_PHYS + AS_FAULTADDRESS(DAs), 0x0000000098765000ull);
  MmioPoke64(GPU_MMIO_PHYS + AS_TRANSCFG(DAs), 0x00000000420001C6ull);
  MmioPoke64(GPU_MMIO_PHYS + AS_FAULTEXTRA(DAs), 0x0000000011223344ull);
  kshim_mmio_poke32(GPU_MMIO_PHYS + AS_FAULTSTATUS(DAs), 0x047002C2u);
  kshim_mmio_poke32(GPU_MMIO_PHYS + AS_STATUS(DAs), 0x00000003u);
  kshim_mmio_poke32(GPU_MMIO_PHYS + MMU_INT_BASE + INT_RAWSTAT, 0x00030003u);
  kshim_mmio_poke32(GPU_MMIO_PHYS + GPU_FAULT_STATUS, 0x00000180u);
  MmioPoke64(GPU_MMIO_PHYS + GPU_FAULT_ADDR, 0x0000000098765000ull);
  RK3588GPU_AS_DUMP_IN in;
  RK3588GPU_AS_DUMP_OUT out;
  ExReInitializeRundownProtection(&Dev->HwRundown);       // POWER_ON 之前是"已收尾"：这里按上电之后取引用
  RtlZeroMemory(&in, sizeof in);
  RtlZeroMemory(&out, sizeof out);
  out.Transtab = 0xDEADBEEFull;
  in.As = DAs;
  in.Flags = RK3588GPU_AS_F_WALK;
  in.Va = MMU_MAP_VA;
  st = GpuQueryAsDump(Dev, &in, &out);
  KCHECK(st == STATUS_SUCCESS && out.Transtab == 0x0000000A12345000ull && out.Memattr == 0x000000004C4C4C4Cull &&
         out.Lockaddr == 0x000000000001AB00ull && out.FaultAddress == 0x0000000098765000ull &&
         out.Transcfg == 0x00000000420001C6ull && out.FaultExtra == 0x0000000011223344ull &&
         out.FaultStatus == 0x047002C2u && out.Status == 0x00000003u && out.MmuRawStat == 0x00030003u &&
         out.GpuFaultStatus == 0x00000180u && out.GpuFaultAddress == 0x0000000098765000ull &&
         out.WalkPhys == MapPa && out.WalkLevels == MCUPT_LEVELS && out.WalkPte[MCUPT_LEVELS - 1u] == Desc[MCUPT_LEVELS - 1u],
    "GpuQueryAsDump(AS1, WALK at 0x%llx): status 0x%08lx, transtab 0x%llx memattr 0x%llx lockaddr 0x%llx faultaddr 0x%llx "
    "transcfg 0x%llx faultextra 0x%llx (want the poked registers), faultstatus 0x%x status 0x%x rawstat 0x%x gpufault 0x%x "
    "0x%llx, walk pa 0x%llx levels %u l3 0x%llx (want 0x%llx/%u/0x%llx)", MMU_MAP_VA, st, out.Transtab, out.Memattr,
    out.Lockaddr, out.FaultAddress, out.Transcfg, out.FaultExtra, out.FaultStatus, out.Status, out.MmuRawStat,
    out.GpuFaultStatus, out.GpuFaultAddress, out.WalkPhys, out.WalkLevels, out.WalkPte[MCUPT_LEVELS - 1u], MapPa,
    MCUPT_LEVELS, Desc[MCUPT_LEVELS - 1u]);

  // 11. 入参拒绝与 rundown（GPU 没上电）：AS 号越界、未知标志位、rundown 已完成
  in.Flags = 0u;
  in.As = GPU_AS_COUNT;
  NTSTATUS badAs = GpuQueryAsDump(Dev, &in, &out);
  in.As = DAs;
  in.Flags = 0x00000002u;
  NTSTATUS badFlags = GpuQueryAsDump(Dev, &in, &out);
  ExRundownCompleted(&Dev->HwRundown);
  in.Flags = 0u;
  NTSTATUS notReady = GpuQueryAsDump(Dev, &in, &out);
  KCHECK(badAs == STATUS_INVALID_PARAMETER && badFlags == STATUS_INVALID_PARAMETER && notReady == STATUS_DEVICE_NOT_READY,
    "GpuQueryAsDump refusals: AS %u 0x%08lx, unknown flag 0x%08lx (want STATUS_INVALID_PARAMETER), rundown completed 0x%08lx "
    "(want STATUS_DEVICE_NOT_READY)", GPU_AS_COUNT, badAs, badFlags, notReady);

  RtlZeroMemory(&Dev->Mmu, sizeof Dev->Mmu);
  RtlZeroMemory(&Dev->Pool, sizeof Dev->Pool);
  if (Pool != NULL) {
    ExFreePoolWithTag(Pool, RKG_POOL_TAG);
  }
  GpuWinDrop(Dev);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// =====================================================================================================================
// 13. vopmmu.c：窗口识别、故障中断、运行期排空、恢复计划与漏表/哑页
// =====================================================================================================================
static ULONG64 VopSelfPa(void *Ctx, uint32_t Page)
{
  return ((const ULONG64 *)Ctx)[Page];
}

static BOOLEAN TpPage(ULONG64 Pa, PUCHAR *Cpu)
{
  for (ULONG i = 0; i < TP_MAX; i++) {
    if (g_Tp[i].Mdl != NULL && g_Tp[i].Pa == Pa) {
      *Cpu = g_Tp[i].Cpu;
      return TRUE;
    }
  }
  *Cpu = NULL;
  return FALSE;
}

static VOID TestVopMmuIrqAndDrain(VOID)
{
  static DRIVER_OBJECT Drv;
  UNICODE_STRING SvcPath;
  static const WCHAR kSvcPath[] = L"\\Registry\\Machine\\SYSTEM\\CurrentControlSet\\Services\\rk3588gpu";

  KmdCaseBegin("vopmmu-irq-drain");
  PGPU_DEVICE Dev = MemDevAdd();
  PRKG_ENGINE Eng = RkgEng(Dev);
  const ULONG64 WinPage = RKG_VOPMMU_WIN_PHYS & ~(ULONG64)(PAGE_SIZE - 1);
  const ULONG64 AltPa = 0x00000000FDDA0000ull;
  (VOID)kshim_mmio_add("vopmmu", WinPage, PAGE_SIZE, NULL, NULL, NULL);
  (VOID)kshim_mmio_add("vopmmu2", AltPa, PAGE_SIZE, NULL, NULL, NULL);
  const ULONG64 G0 = RKG_VOPMMU_WIN_PHYS;
  const ULONG64 G1 = RKG_VOPMMU_WIN_PHYS + RKG_VOPMMU_GROUP_STRIDE;
  ULONG out0 = kshim_mem_outstanding();
  // 文件静态的累计泄漏计数没有公开的复位入口（design 里它跨设备重启累积）；本用例按自己的基线比较，收尾处记录终值，
  //   不再假定它是 0——否则用例的顺序就成了隐式前提
  uint32_t leakBase = RkgVopMmuLeakCount();

  // 1. RkgVopMmuSetWindow(识别的窗口) → RkgVopMmuCreate 按给定的基址映射；SetWindow(NULL) 回到固定地址
  RKG_VOPMMU_WIN Win;
  RtlZeroMemory(&Win, sizeof Win);
  Win.Have = 1u;
  Win.Index = 3u;
  Win.Pa = AltPa;
  Win.Len = RKG_VOPMMU_WIN_LEN;
  Win.ShortIndex = RKG_VOPMMU_WIN_NONE;
  RkgVopMmuSetWindow(&Win);
  RkgVopMmuCreate();
  kshim_mmio_poke32(AltPa + RKG_VOPMMU_REG_STATUS, 0x00000111u);
  kshim_mmio_poke32(AltPa + RKG_VOPMMU_GROUP_STRIDE + RKG_VOPMMU_REG_STATUS, 0x00000222u);
  uint32_t s0 = 0u, s1 = 0u;
  uint32_t live = RkgVopMmuStatusNow(&s0, &s1);
  KCHECK(live == 1u && s0 == 0x00000111u && s1 == 0x00000222u,
    "RkgVopMmuSetWindow(resource 3, pa 0x%llx) + Create: StatusNow %u (want 1), grp0 0x%x grp1 0x%x (want 0x111/0x222 from "
    "the given window)", AltPa, live, s0, s1);
  RkgVopMmuSetWindow(NULL);
  RkgVopMmuCreate();
  kshim_mmio_poke32(G0 + RKG_VOPMMU_REG_STATUS, 0x00000300u);
  kshim_mmio_poke32(G1 + RKG_VOPMMU_REG_STATUS, 0x000000C0u);
  s0 = s1 = 0u;
  live = RkgVopMmuStatusNow(&s0, &s1);
  KCHECK(live == 1u && s0 == 0x00000300u && s1 == 0x000000C0u,
    "RkgVopMmuSetWindow(NULL) falls back to the fixed window: StatusNow %u, grp0 0x%x grp1 0x%x (want 0x300/0xC0)",
    live, s0, s1);

  // 2. 建表：目录、光圈页表、哑页与哑页表（后续排空与自管页表项都以它为基准）
  //    一份新表要到的表页：光圈 256 张 + 哑页、目录页与哑页表 3 张 + 固件恒等窗口覆盖的目录项各一张（每项一张页表页）。
  //    表页缓存每取一页 = 一次 MmAllocatePagesForMdlEx = kshim 记两块（MDL 与页），所以块数恰好是页数的 2 倍。
  const ULONG IdTables = (ULONG)((((BOARD_FW_SCAN_PA + BOARD_FW_SCAN_LEN - 1ull) >> 22) - (BOARD_FW_SCAN_PA >> 22)) + 1ull);
  const ULONG BuildPages = (ULONG)RKG_VOPMMU_APERTURE_TABLES + 3u + IdTables;
  ULONG tpBuild0 = g_TpLive;
  uint32_t b = RkgVopMmuTableBuild(Eng, BOARD_FW_SCAN_PA, BOARD_FW_SCAN_LEN);
  ULONG64 DirPa = RkgVopMmuTableDirPa();
  PUCHAR DirCpu = NULL;
  BOOLEAN dirOk = TpPage(DirPa, &DirCpu);
  RKG_VOPMMU_APTE ap;
  RtlZeroMemory(&ap, sizeof ap);
  uint32_t apSt = RkgVopMmuAperturePte(0x103u, &ap);
  ULONG64 DummyPa = RkgVidMmuEntPa(ap.Ent);
  KCHECK(b == RKG_VOPMMU_BUILD_OK && DirPa != 0u && dirOk && apSt == RKG_VOPMMU_APTE_DUMMY && DummyPa != 0u &&
         RkgVopMmuLeakCount() == leakBase && g_TpLive == tpBuild0 + BuildPages &&
         kshim_mem_outstanding() == out0 + 2u * BuildPages,
    "RkgVopMmuTableBuild: result %u (want OK), dir pa 0x%llx (page in the table cache %u), dummy pa 0x%llx (AperturePte %u), "
    "leaks %u (want the case baseline %u), table pages +%lu (want %lu), blocks %lu (want %lu = %lu page(s) x 2 blocks per page)",
    b, DirPa, dirOk, DummyPa, apSt, RkgVopMmuLeakCount(), leakBase, g_TpLive - tpBuild0, BuildPages,
    kshim_mem_outstanding(), out0 + 2u * BuildPages, BuildPages);

  // 3. RkgVopMmuRestorePlan：逐组分类（打开/保持/换目录）与第一个口的恒等窗口处置
  RKG_VOPMMU_RESUME Res;
  kshim_mmio_poke32(G0 + RKG_VOPMMU_REG_STATUS, 0u);
  kshim_mmio_poke32(G1 + RKG_VOPMMU_REG_STATUS, 0u);
  kshim_mmio_poke32(G0 + RKG_VOPMMU_REG_DTE_ADDR, 0u);
  kshim_mmio_poke32(G1 + RKG_VOPMMU_REG_DTE_ADDR, 0u);
  RtlZeroMemory(&Res, sizeof Res);
  uint32_t rp = RkgVopMmuRestorePlan(BOARD_FW_SCAN_PA + 0x2000ull, PAGE_SIZE, &Res);
  KCHECK(rp == 1u && Res.Action[0] == RKG_VOPMMU_RESTORE_OPEN && Res.Action[1] == RKG_VOPMMU_RESTORE_OPEN &&
         Res.Fw == RKG_VOPMMU_FW_INSIDE,
    "RkgVopMmuRestorePlan(paging off, port 0 in the identity window): %u (want 1), actions %u/%u (want OPEN/OPEN), fw %u "
    "(want INSIDE)", rp, Res.Action[0], Res.Action[1], Res.Fw);
  uint32_t dteKeep = (uint32_t)(RkgVidMmuEnt(DirPa, 0u) & RKG_VID_MMU_DTE_RD_MASK);
  kshim_mmio_poke32(G0 + RKG_VOPMMU_REG_STATUS, RKG_VID_MMU_ST_PAGING);
  kshim_mmio_poke32(G0 + RKG_VOPMMU_REG_DTE_ADDR, dteKeep);
  kshim_mmio_poke32(G1 + RKG_VOPMMU_REG_STATUS, RKG_VID_MMU_ST_PAGING);
  kshim_mmio_poke32(G1 + RKG_VOPMMU_REG_DTE_ADDR, 0x22220000u);
  RtlZeroMemory(&Res, sizeof Res);
  rp = RkgVopMmuRestorePlan(0x30000000ull, PAGE_SIZE, &Res);
  KCHECK(rp == 1u && Res.Action[0] == RKG_VOPMMU_RESTORE_KEEP && Res.Action[1] == RKG_VOPMMU_RESTORE_SWITCH &&
         Res.Fw == RKG_VOPMMU_FW_ADD && Res.FwPa == 0x30000000ull && Res.FwLen == PAGE_SIZE,
    "RkgVopMmuRestorePlan(paging on: grp0 our directory, grp1 another; port 0 outside): %u, actions %u/%u (want KEEP/SWITCH), "
    "fw %u pa 0x%llx len 0x%llx (want ADD/0x30000000/0x1000)", rp, Res.Action[0], Res.Action[1], Res.Fw, Res.FwPa, Res.FwLen);
  RtlZeroMemory(&Res, sizeof Res);
  rp = RkgVopMmuRestorePlan(0x00800000ull, PAGE_SIZE, &Res);
  KCHECK(rp == 1u && Res.Fw == RKG_VOPMMU_FW_CLOSE,
    "RkgVopMmuRestorePlan(port 0 inside the driver-managed range): fw %u (want CLOSE)", Res.Fw);

  // 4. 认领之后无中断回 0；一组页错误（地址在任何已映射区间之外）→ READ 寄存器、清 INT_STATUS、发 ZAP 与 FLT_DONE、
  //    目录项改指哑页表（排空）
  RkgVopMmuIrqClaim(1u);
  RKG_VOPMMU_FAULT_SNAP sn;
  memset(&sn, 0xA5, sizeof sn);
  RkgVopMmuFaultSnap(99u, &sn);
  KCHECK(sn.Total == 0u && sn.Iova == 0u && sn.Write == 0u && sn.Status == 0u && RkgVopMmuIrqHandle() == 0u,
    "no interrupt pending: FaultSnap(bad group) all 0 (%u/%u/%u/0x%x), IrqHandle 0 (want 0)", sn.Total, sn.Iova, sn.Write,
    sn.Status);
  volatile ULONG *Dir = (volatile ULONG *)DirCpu;
  ULONG DrIdx = (ULONG)((0xE0000000ull >> 22) & (RKG_VOPMMU_DIR_ENTRIES - 1u));
  BOOLEAN dirWasEmpty = (Dir != NULL && Dir[DrIdx] == 0u);
  kshim_mmio_poke32(G0 + RKG_VOPMMU_REG_INT_STATUS, RKG_VID_MMU_INT_PAGE);
  kshim_mmio_poke32(G0 + RKG_VOPMMU_REG_STATUS, RKG_VID_MMU_ST_FAULT | RKG_VID_MMU_ST_FAULT_WR);
  kshim_mmio_poke32(G0 + RKG_VID_MMU_PAGE_FAULT, 0xE0000000u);
  kshim_mmio_trace_clear();
  uint32_t h1 = RkgVopMmuIrqHandle();
  RkgVopMmuFaultSnap(0u, &sn);
  ULONG zapW = MmioFindWriteVal(G0 + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_ZAP, 0u);
  ULONG fldW = MmioFindWriteVal(G0 + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_FLT_DONE, 0u);
  ULONG iclW = MmioFindWrite(G0 + RKG_VID_MMU_INT_CLEAR, 0u);
  ULONG32 drEnt = (Dir != NULL) ? Dir[DrIdx] : 0u;
  ULONG64 dummyPtPa = RkgVidMmuEntPa(drEnt);
  PUCHAR dummyPtCpu = NULL;
  BOOLEAN dummyPtOk = TpPage(dummyPtPa, &dummyPtCpu);
  BOOLEAN dummyAll = (dummyPtOk && dummyPtCpu != NULL) ? TRUE : FALSE;
  if (dummyAll) {
    for (ULONG i = 0; i < RKG_VOPMMU_PT_ENTRIES; i++) {
      if (((volatile ULONG *)dummyPtCpu)[i] != RkgVopMmuCalcEnt(DummyPa)) {
        dummyAll = FALSE;
        break;
      }
    }
  }
  KCHECK(h1 == 1u && sn.Total == 1u && sn.Iova == 0xE0000000u && sn.Write == 1u &&
         sn.Status == (RKG_VID_MMU_ST_FAULT | RKG_VID_MMU_ST_FAULT_WR) && dirWasEmpty && drEnt != 0u && dummyPtOk && dummyAll &&
         zapW != MAXULONG && fldW != MAXULONG && zapW < fldW && iclW != MAXULONG,
    "page fault outside every interval: handle %u, snap total %u iova 0x%x write %u status 0x%x (want 1/1/0xE0000000/1/0x22), "
    "directory entry 0x%x (was 0: %u) -> dummy page table 0x%llx (in cache %u, all 1024 entries point at the dummy page %u), "
    "command writes zap #%ld flt_done #%ld int_clear #%ld", h1, sn.Total, sn.Iova, sn.Write, sn.Status, drEnt, dirWasEmpty,
    dummyPtPa, dummyPtOk, dummyAll, (LONG)(zapW == MAXULONG ? -1 : (LONG)zapW), (LONG)(fldW == MAXULONG ? -1 : (LONG)fldW),
    (LONG)(iclW == MAXULONG ? -1 : (LONG)iclW));

  // 5. 自管区里的页错误不写目录项（区间里的表项归 MAP/UNMAP 与自管路径）
  ULONG DrIdx1 = (ULONG)((RKG_VOPMMU_CURSOR_BASE >> 22) & (RKG_VOPMMU_DIR_ENTRIES - 1u));
  ULONG drEnt1Before = (Dir != NULL) ? Dir[DrIdx1] : 0xFFFFFFFFu;
  kshim_mmio_poke32(G0 + RKG_VOPMMU_REG_INT_STATUS, RKG_VID_MMU_INT_PAGE);
  kshim_mmio_poke32(G0 + RKG_VID_MMU_PAGE_FAULT, RKG_VOPMMU_CURSOR_BASE);
  uint32_t h2 = RkgVopMmuIrqHandle();
  ULONG drEnt1After = (Dir != NULL) ? Dir[DrIdx1] : 0xFFFFFFFFu;
  RkgVopMmuFaultSnap(0u, &sn);
  KCHECK(h2 == 1u && drEnt1Before == 0u && drEnt1After == 0u && sn.Total == 2u && sn.Iova == RKG_VOPMMU_CURSOR_BASE,
    "page fault inside the driver-managed range: handle %u, snap total %u iova 0x%x (want 1/2/0x400000), directory entry %u -> "
    "%u (want 0 -> 0: the ISR does not write a table entry there)", h2, sn.Total, sn.Iova, drEnt1Before, drEnt1After);

  // 6. RkgVopMmuIrqLog：第一次写全并累计 Page 计数；垂直同步清掉每帧计数之后同一批故障不再被累计
  uint64_t fc0 = RkgVopMmuFaultCount();
  RkgVopMmuIrqLog();
  uint64_t fc1 = RkgVopMmuFaultCount();
  RkgVopMmuIrqFrame();
  RkgVopMmuIrqLog();
  uint64_t fc2 = RkgVopMmuFaultCount();
  KCHECK(fc0 == 0u && fc1 == 2u && fc2 == fc1,
    "RkgVopMmuFaultCount after two faults: %llu -> %llu -> %llu (want 0 -> 2 -> 2: IrqLog accumulates the per-frame pages, "
    "and the same two faults are no longer counted after the vertical sync cleared them)", fc0, fc1, fc2);

  // 7. 风暴：超过阈值的页错误把两组 INT_MASK 写 0；垂直同步发 FLT_DONE 并把屏蔽写回 3、清每帧计数
  for (ULONG i = 0; i <= RKG_VOPMMU_STORM_LIMIT; i++) {
    kshim_mmio_poke32(G0 + RKG_VOPMMU_REG_INT_STATUS, RKG_VID_MMU_INT_PAGE);
    kshim_mmio_poke32(G0 + RKG_VID_MMU_PAGE_FAULT, RKG_VOPMMU_CURSOR_BASE);
    (VOID)RkgVopMmuIrqHandle();
  }
  RkgVopMmuFaultSnap(0u, &sn);
  ULONG32 m0 = kshim_mmio_peek32(G0 + RKG_VOPMMU_REG_INT_MASK);
  ULONG32 m1 = kshim_mmio_peek32(G1 + RKG_VOPMMU_REG_INT_MASK);
  KCHECK(sn.Total == 2u + (uint32_t)RKG_VOPMMU_STORM_LIMIT + 1u && m0 == 0u && m1 == 0u,
    "page fault storm: snap total %u (want %u), both INT_MASK 0x%x/0x%x (want 0/0)", sn.Total,
    2u + (uint32_t)RKG_VOPMMU_STORM_LIMIT + 1u, m0, m1);
  RkgVopMmuIrqLog();
  uint64_t fc3 = RkgVopMmuFaultCount();
  kshim_mmio_poke32(G0 + RKG_VOPMMU_REG_STATUS, RKG_VID_MMU_ST_PAGING | RKG_VID_MMU_ST_FAULT);
  kshim_mmio_poke32(G1 + RKG_VOPMMU_REG_STATUS, RKG_VID_MMU_ST_PAGING);
  kshim_mmio_trace_clear();
  RkgVopMmuIrqFrame();
  ULONG fld2 = MmioFindWriteVal(G0 + RKG_VID_MMU_COMMAND, RKG_VID_MMU_CMD_FLT_DONE, 0u);
  ULONG32 fm0 = kshim_mmio_peek32(G0 + RKG_VOPMMU_REG_INT_MASK);
  ULONG32 fm1 = kshim_mmio_peek32(G1 + RKG_VOPMMU_REG_INT_MASK);
  RkgVopMmuIrqLog();
  uint64_t fc4 = RkgVopMmuFaultCount();
  KCHECK(fc3 == 259u && fld2 != MAXULONG && fm0 == RKG_VOPMMU_IRQ_MASK && fm1 == RKG_VOPMMU_IRQ_MASK && fc4 == fc3,
    "storm counters and vertical sync: FaultCount %llu (want 259 = the 2 logged faults + 257 storm faults), FLT_DONE write #%ld, "
    "INT_MASK back to 0x%x/0x%x (want both 0x%x), FaultCount after a fault-free frame %llu (want %llu: per-frame page counters "
    "cleared)", fc3, (LONG)(fld2 == MAXULONG ? -1 : (LONG)fld2), fm0, fm1, RKG_VOPMMU_IRQ_MASK, fc4, fc3);

  // 8. 一帧之后再来一笔页错误：计数从 1 重新累计
  kshim_mmio_poke32(G0 + RKG_VOPMMU_REG_INT_STATUS, RKG_VID_MMU_INT_PAGE);
  kshim_mmio_poke32(G0 + RKG_VID_MMU_PAGE_FAULT, RKG_VOPMMU_CURSOR_BASE);
  (VOID)RkgVopMmuIrqHandle();
  RkgVopMmuIrqLog();
  KCHECK(RkgVopMmuFaultCount() == fc4 + 1u,
    "one page fault after a frame adds exactly one to FaultCount: %llu -> %llu", fc4, RkgVopMmuFaultCount());

  // 9. 打开的每一笔写之前同步写穿（RkgVopMmuSeqBeforeWr 的 GpuLogPersistStep）：LiveLog 下的 ZwCreateFile 次数
  KmdRegEnable(TRUE);
  KmdRegSetDword(KMD_REG_PARAMETERS, L"LiveLog", 1);
  memset(&Drv, 0, sizeof Drv);
  RtlInitUnicodeString(&SvcPath, kSvcPath);
  GpuLogInit(&Drv, &SvcPath);
  GpuLogSetStepPersist(TRUE);
  KmdLogWatch(NULL);
  RkgVopMmuIrqMask(1u);
  ULONG creates = KmdLogCreates();
  GpuLogSetStepPersist(FALSE);
  KmdRegSetDword(KMD_REG_PARAMETERS, L"LiveLog", 0);
  GpuLogInit(&Drv, &SvcPath);
  KCHECK(creates == 3u && kshim_mmio_peek32(G0 + RKG_VOPMMU_REG_INT_MASK) == RKG_VOPMMU_IRQ_MASK &&
         kshim_mmio_peek32(G1 + RKG_VOPMMU_REG_INT_MASK) == RKG_VOPMMU_IRQ_MASK,
    "RkgVopMmuIrqMask with step persistence on: %lu write-through attempt(s) (want 3: one per GpuLogPersistStep — the two "
    "register writes and the closing step, each opening the log file once), INT_MASK 0x%x/0x%x (want 0x%x)", creates,
    kshim_mmio_peek32(G0 + RKG_VOPMMU_REG_INT_MASK), kshim_mmio_peek32(G1 + RKG_VOPMMU_REG_INT_MASK), RKG_VOPMMU_IRQ_MASK);

  // 10. 自管页表项：SelfMap 写 RkgVopMmuCalcEnt(给定页)，SelfUnmap 之后同一批项改指驱动哑页（SelfDummyPa）
  static const ULONG64 SelfPas[2] = { 0x0000000020000000ull, 0x0000000020001000ull };
  uint32_t sOk = RkgVopMmuSelfMap(RKG_VOPMMU_LUT_BASE, 0x2000u, VopSelfPa, (void *)SelfPas);
  ULONG pti = (ULONG)((RKG_VOPMMU_LUT_BASE >> 12) & (RKG_VOPMMU_PT_ENTRIES - 1u));
  ULONG di = (ULONG)((RKG_VOPMMU_LUT_BASE >> 22) & (RKG_VOPMMU_DIR_ENTRIES - 1u));
  ULONG64 ptPa = RkgVidMmuEntPa((Dir != NULL) ? Dir[di] : 0u);
  PUCHAR ptCpu = NULL;
  BOOLEAN ptOk = TpPage(ptPa, &ptCpu);
  volatile ULONG *Pt = (volatile ULONG *)ptCpu;
  ULONG32 e0 = (Pt != NULL) ? Pt[pti] : 0u;
  ULONG32 e1 = (Pt != NULL) ? Pt[pti + 1u] : 0u;
  RkgVopMmuSelfUnmap(RKG_VOPMMU_LUT_BASE, 0x2000u);
  ULONG32 u0 = (Pt != NULL) ? Pt[pti] : 0u;
  ULONG32 u1 = (Pt != NULL) ? Pt[pti + 1u] : 0u;
  RKG_VOPMMU_AP_STATS zs;
  memset(&zs, 0xA5, sizeof zs);
  RkgVopMmuApStats(&zs);
  KCHECK(sOk == 1u && ptOk && e0 == RkgVopMmuCalcEnt(SelfPas[0]) && e1 == RkgVopMmuCalcEnt(SelfPas[1]) &&
         u0 == RkgVopMmuCalcEnt(DummyPa) && u1 == RkgVopMmuCalcEnt(DummyPa) && DummyPa != 0u && zs.ZapPending == 1u,
    "self mapping: SelfMap %u, table page %u, entries 0x%x/0x%x (want CalcEnt(0x%llx/0x%llx)), after SelfUnmap 0x%x/0x%x "
    "(want the dummy page 0x%llx on both); paging not live -> the table flush is pending (%u, want 1)", sOk, ptOk, e0, e1,
    SelfPas[0], SelfPas[1], u0, u1, DummyPa, zs.ZapPending);

  // 11. 拆表把全部页与映射还回去；保留表（KeepTable）让泄漏计数非 0，且此后拒绝再建表
  RkgVopMmuTableTearDown(Eng);
  uint32_t leaks0 = RkgVopMmuLeakCount();
  ULONG afterTear = kshim_mem_outstanding();
  KCHECK(RkgVopMmuTableDirPa() == 0u && leaks0 == leakBase && afterTear == out0,
    "after RkgVopMmuTableTearDown: dir pa 0x%llx (want 0), leaks %u (want the case baseline %u: the teardown does not bump it), "
    "blocks %lu (want %lu)", RkgVopMmuTableDirPa(), leaks0, leakBase, afterTear, out0);
  uint32_t k1 = RkgVopMmuKeepTable();
  uint32_t k2 = RkgVopMmuKeepTable();
  uint32_t rb = RkgVopMmuTableBuild(Eng, BOARD_FW_SCAN_PA, BOARD_FW_SCAN_LEN);
  KCHECK(k1 == leakBase + 1u && k2 == leakBase + 2u && RkgVopMmuLeakCount() == leakBase + 2u &&
         rb == RKG_VOPMMU_BUILD_REFUSED && RkgVopMmuTableDirPa() == 0u && kshim_mem_outstanding() == out0,
    "RkgVopMmuKeepTable: %u then %u (want %u then %u = baseline + 1/+2), LeakCount %u (want %u), rebuild %u (want REFUSED), dir "
    "pa 0x%llx (want 0), blocks %lu (want %lu)", k1, k2, leakBase + 1u, leakBase + 2u, RkgVopMmuLeakCount(), leakBase + 2u, rb,
    RkgVopMmuTableDirPa(), kshim_mem_outstanding(), out0);

  // 12. 收尾：RkgVopMmuDestroy 只解除窗口映射与探测标志，不复位文件静态的泄漏计数与"留表"标志（生产里它们跨设备重启
  //     累积、没有公开的复位/清零入口，见 docs\display\boot-bugcheck\stop-handback\design.md 的裁定）。这里把终值显式
  //     写出来，后续用例各自按基线比较，不再把"计数为 0"当成用例顺序的隐式前提。
  RkgVopMmuDestroy();
  uint32_t rb2 = RkgVopMmuTableBuild(Eng, BOARD_FW_SCAN_PA, BOARD_FW_SCAN_LEN);
  KCHECK(RkgVopMmuLeakCount() == leakBase + 2u && RkgVopMmuTableDirPa() == 0u && rb2 == RKG_VOPMMU_BUILD_REFUSED,
    "after RkgVopMmuDestroy: leaks %u (want %u = baseline + 2: the counter is a file static with no public reset, it stays "
    "across device restarts by design), dir pa 0x%llx (want 0), rebuild %u (want REFUSED: the kept-table flag also survives "
    "the destroy)", RkgVopMmuLeakCount(), leakBase + 2u, RkgVopMmuTableDirPa(), rb2);
  RkgVopMmuSetWindow(NULL);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// =====================================================================================================================
// 14. vmmu.c：视频单元影子页表的建表、叶级/整表同步、未映射查询与释放（VID-MMU-SHAD）
// =====================================================================================================================
static VOID TestVidShadTable(VOID)
{
  KmdCaseBegin("vid-shad-table");
  PGPU_DEVICE Dev = MemDevAdd();
  ULONG out0 = kshim_mem_outstanding();
  ULONG tp0 = g_TpLive;
  PRKG_PROCESS P = ProcCreate(Dev, (HANDLE)(ULONG_PTR)0x6900);

  // 一张四级 GPU 页表：root → t2 → t1 → leaf，0x00100000 映到 data 页（1 MiB，低于预留区 2 MiB）
  VM_PT root, t2, t1, leaf, data, ups, dwn, csrc, cdst;
  PtAlloc(&root);
  PtAlloc(&t2);
  PtAlloc(&t1);
  PtAlloc(&leaf);
  PtAlloc(&data);
  PtAlloc(&ups);
  PtAlloc(&dwn);
  PtAlloc(&csrc);
  PtAlloc(&cdst);
  ULONG64 rootPa = (ULONG64)MmGetPhysicalAddress((PVOID)root.Va).QuadPart;
  ULONG64 t2Pa = (ULONG64)MmGetPhysicalAddress((PVOID)t2.Va).QuadPart;
  ULONG64 t1Pa = (ULONG64)MmGetPhysicalAddress((PVOID)t1.Va).QuadPart;
  ULONG64 leafPa = (ULONG64)MmGetPhysicalAddress((PVOID)leaf.Va).QuadPart;
  ULONG64 dataPa = (ULONG64)MmGetPhysicalAddress((PVOID)data.Va).QuadPart;
  const ULONG64 Va = 0x0000000000100000ull;
  ULONG LeafIdx = (ULONG)((Va >> PAGE_SHIFT) & (RKG_VID_SHAD_GPU_ENTRIES - 1u));
  root.Va[0] = MCUPT_DESC_TABLE | (t2Pa & MCUPT_PA_MASK);
  t2.Va[0] = MCUPT_DESC_TABLE | (t1Pa & MCUPT_PA_MASK);
  t1.Va[0] = MCUPT_DESC_TABLE | (leafPa & MCUPT_PA_MASK);
  leaf.Va[LeafIdx] = MCUPT_DESC_TABLE | (dataPa & MCUPT_PA_MASK);
  BOOLEAN upd = TRUE;
  RkgVmSetRoot(P->Vm, rootPa, 512, TRUE, &upd);

  // 1. 建第 2 版的影子：按根表首次填充，目录与页表页都从表页缓存里取
  ULONG sync0 = Dev->Vid->ShadSync;
  ULONG walk0 = Dev->Vid->ShadWalk;
  NTSTATUS st = RkgVidShadCreate(Dev, P);
  PUCHAR v2DirCpu = NULL;
  BOOLEAN v2DirOk = TpPage(P->VidShadPa, &v2DirCpu);
  volatile ULONG *v2Dir = (volatile ULONG *)v2DirCpu;
  ULONG div = (ULONG)((Va >> 22) & (RKG_VID_SHAD_DIR_ENTRIES - 1u));
  ULONG64 v2PtPa = RkgVidMmuEntPa((v2Dir != NULL) ? v2Dir[div] : 0u);
  PUCHAR v2PtCpu = NULL;
  BOOLEAN v2PtOk = TpPage(v2PtPa, &v2PtCpu);
  volatile ULONG *v2Pt = (volatile ULONG *)v2PtCpu;
  KCHECK(st == STATUS_SUCCESS && P->VidShad != NULL && P->VidShadPa != 0u && Dev->Vid->ShadCreate == 1u &&
         Dev->Vid->VidShadAll == (PVOID)P->VidShad && Dev->Vid->ShadWalk == walk0 + 512u && Dev->Vid->ShadSync == sync0 + 512u &&
         v2DirOk && v2PtOk && v2Dir[div] != 0u && v2Pt[LeafIdx] == RkgVidMmuEnt(dataPa, RKG_VID_MMU_ENT_VALID | RKG_VID_MMU_ENT_READ | RKG_VID_MMU_ENT_WRITE),
    "RkgVidShadCreate: status 0x%08lx, VidShad %p dir 0x%llx (page in cache %u, linked %u), walked +%lu (want 512: the root's "
    "single leaf table is walked in full), synced +%lu (want 512: the one mapped page plus the 511 entries written as zero in "
    "that leaf table); dir[%u] 0x%x -> pt 0x%llx (in cache %u), pte %u 0x%x (want 0x%x)", st, P->VidShad, P->VidShadPa, v2DirOk,
    Dev->Vid->VidShadAll == (PVOID)P->VidShad, Dev->Vid->ShadWalk - walk0, Dev->Vid->ShadSync - sync0, div,
    (v2Dir != NULL) ? v2Dir[div] : 0u, v2PtPa, v2PtOk, LeafIdx, (v2Pt != NULL) ? v2Pt[LeafIdx] : 0u,
    RkgVidMmuEnt(dataPa, RKG_VID_MMU_ENT_VALID | RKG_VID_MMU_ENT_READ | RKG_VID_MMU_ENT_WRITE));

  // 2. VSI 的影子：PTA[0] = RkgVidVsiPta(目录)，目录项与页表项用 VSI 的编码
  st = RkgVidShadCreateVsi(Dev, P);
  ULONG64 vsiPtaPa = P->VidShadVsiPta;
  PUCHAR vsiPtaCpu = NULL;
  BOOLEAN vsiPtaOk = TpPage(vsiPtaPa, &vsiPtaCpu);
  volatile ULONG *vsiPta = (volatile ULONG *)vsiPtaCpu;
  uint32_t pta0 = (vsiPta != NULL) ? vsiPta[0] : 0u;
  ULONG64 vsiDirPa = RkgVidVsiPtaPa(pta0);
  PUCHAR vsiDirCpu = NULL;
  BOOLEAN vsiDirOk = TpPage(vsiDirPa, &vsiDirCpu);
  volatile ULONG *vsiDir = (volatile ULONG *)vsiDirCpu;
  ULONG64 vsiPtPa = RkgVidVsiDtePa((vsiDir != NULL) ? vsiDir[div] : 0u);
  PUCHAR vsiPtCpu = NULL;
  BOOLEAN vsiPtOk = TpPage(vsiPtPa, &vsiPtCpu);
  volatile ULONG *vsiPt = (volatile ULONG *)vsiPtCpu;
  uint32_t ptaWant = 0u;
  uint32_t ptaCalc = RkgVidVsiPta(vsiDirPa, &ptaWant);
  KCHECK(st == STATUS_SUCCESS && P->VidShadVsi != NULL && vsiPtaOk && pta0 != 0u && ptaCalc == 1u && ptaWant == pta0 && vsiDirOk &&
         vsiDir[div] != 0u && vsiPtOk &&
         vsiPt[LeafIdx] == RkgVidVsiPte(dataPa, RKG_VID_VSI_PTE_VALID | RKG_VID_VSI_PTE_WRITE) && Dev->Vid->ShadCreate == 2u,
    "RkgVidShadCreateVsi: status 0x%08lx, VidShadVsi %p, PTA pa 0x%llx (in cache %u) entry 0x%x, dir 0x%llx (in cache %u), "
    "pt 0x%llx, pte 0x%x (want 0x%x), creates %lu (want 2)", st, P->VidShadVsi, vsiPtaPa, vsiPtaOk, pta0, vsiDirPa,
    vsiDirOk, vsiPtPa, (vsiPt != NULL) ? vsiPt[LeafIdx] : 0u,
    RkgVidVsiPte(dataPa, RKG_VID_VSI_PTE_VALID | RKG_VID_VSI_PTE_WRITE), Dev->Vid->ShadCreate);

  // 3. 叶级同步（走真实的 BuildPagingBuffer 立即路径）：两份影子都写上刚改的项
  const ULONG64 Va2 = 0x0000000000110000ull;
  VM_PT nd;
  PtAlloc(&nd);
  ULONG64 newPa = (ULONG64)MmGetPhysicalAddress((PVOID)nd.Va).QuadPart;
  ULONG pti2 = (ULONG)((Va2 >> PAGE_SHIFT) & (RKG_VID_SHAD_PT_ENTRIES - 1u));
  DXGK_PTE pte;
  RtlZeroMemory(&pte, sizeof pte);
  pte.Valid = 1u;
  pte.PageAddress = newPa >> PAGE_SHIFT;
  sync0 = Dev->Vid->ShadSync;
  st = PgUpdateRepeat(Dev, P, &ups, 0, Va2, pti2, 1, &pte);
  KCHECK(st == STATUS_SUCCESS && ups.Va[pti2] != 0u && v2DirOk && v2PtOk && vsiPtOk &&
         v2Pt[pti2] == RkgVidMmuEnt(newPa, RKG_VID_MMU_ENT_VALID | RKG_VID_MMU_ENT_READ | RKG_VID_MMU_ENT_WRITE) &&
         vsiPt[pti2] == RkgVidVsiPte(newPa, RKG_VID_VSI_PTE_VALID | RKG_VID_VSI_PTE_WRITE) && Dev->Vid->ShadSync == sync0 + 2u,
    "leaf update 0x%llx: status 0x%08lx, table entry 0x%llx, shadow v2 0x%x vsi 0x%x (want 0x%x/0x%x), synced +%lu (want 2)",
    Va2, st, ups.Va[pti2], (v2Pt != NULL) ? v2Pt[pti2] : 0u, (vsiPt != NULL) ? vsiPt[pti2] : 0u,
    RkgVidMmuEnt(newPa, RKG_VID_MMU_ENT_VALID | RKG_VID_MMU_ENT_READ | RKG_VID_MMU_ENT_WRITE),
    RkgVidVsiPte(newPa, RKG_VID_VSI_PTE_VALID | RKG_VID_VSI_PTE_WRITE), Dev->Vid->ShadSync - sync0);

  // 4. RkgVidShadUnmappedOf：表单里标了地址、影子里没有映射的项找出来；有映射、或格式没有影子时回 0
  RKG_VID_SUB_PRIV Priv;
  RtlZeroMemory(&Priv, sizeof Priv);
  Priv.Unit = RKG_VID_SUB_UNIT_VDPU381;
  Priv.Format = RKG_VID_SUB_FMT_HEVC;
  Priv.Count = 1u;
  Priv.Entry[0].Reg = 0x0200u;
  uint32_t i1 = 0xFFFFu, r1 = 0xFFFFu, v1 = 0xFFFFFFFFu;
  uint32_t i2 = 0xFFFFu, r2 = 0xFFFFu, v2out = 0xFFFFFFFFu;
  uint32_t i3 = 0xFFFFu, r3 = 0xFFFFu, v3out = 0xFFFFFFFFu;
  uint32_t i4 = 0xFFFFu, r4 = 0xFFFFu, v4out = 0xFFFFFFFFu;
  Priv.Entry[0].Value = (uint32_t)Va2;
  uint32_t hitMapped = RkgVidShadUnmappedOf(P, RKG_VID_HELD_FMT_V2, RKG_VID_SUB_UNIT_VDPU381, &Priv, Priv.Entry, Priv.Count,
                                            &i1, &r1, &v1);
  Priv.Entry[0].Value = 0x00700000u;
  uint32_t hitUnmapped = RkgVidShadUnmappedOf(P, RKG_VID_HELD_FMT_V2, RKG_VID_SUB_UNIT_VDPU381, &Priv, Priv.Entry, Priv.Count,
                                              &i2, &r2, &v2out);
  uint32_t hitVsi = RkgVidShadUnmappedOf(P, RKG_VID_HELD_FMT_VSI, RKG_VID_SUB_UNIT_VDPU381, &Priv, Priv.Entry, Priv.Count,
                                         &i3, &r3, &v3out);
  Priv.Entry[0].Value = (uint32_t)Va;
  uint32_t hitVsiMapped = RkgVidShadUnmappedOf(P, RKG_VID_HELD_FMT_VSI, RKG_VID_SUB_UNIT_VDPU381, &Priv, Priv.Entry, Priv.Count,
                                               &i4, &r4, &v4out);
  KCHECK(hitMapped == 0u && hitUnmapped == 1u && i2 == 0u && r2 == 0x0200u && v2out == 0x00700000u && hitVsi == 1u &&
         i3 == 0u && r3 == 0x0200u && v3out == 0x00700000u && hitVsiMapped == 0u,
    "RkgVidShadUnmappedOf: a mapped address in v2 -> %u (want 0); an unmapped one in v2 -> %u (idx %u reg 0x%x va 0x%x, want "
    "1/0/0x200/0x700000), the same in VSI -> %u (idx %u reg 0x%x va 0x%x); a mapped address in VSI -> %u (want 0)", hitMapped,
    hitUnmapped, i2, r2, v2out, hitVsi, i3, r3, v3out, hitVsiMapped);

  // 5. 清一项：同一项写成无效 → 两份影子都清 0，各清一批 TLB（没有在执行的作业：判为 idle）
  ULONG clr0 = Dev->Vid->ShadClear;
  ULONG bat0 = Dev->Vid->ShadZapBatch;
  ULONG idle0 = Dev->Vid->ShadZapPick[RKG_VID_SHAD_ZAP_IDLE];
  DXGK_PTE inval;
  RtlZeroMemory(&inval, sizeof inval);
  st = PgUpdateRepeat(Dev, P, &dwn, 0, Va2, pti2, 1, &inval);
  KCHECK(st == STATUS_SUCCESS && dwn.Va[pti2] == 0u && v2PtOk && vsiPtOk && v2Pt[pti2] == 0u && vsiPt[pti2] == 0u &&
         Dev->Vid->ShadClear == clr0 + 2u && Dev->Vid->ShadZapBatch == bat0 + 1u &&
         Dev->Vid->ShadZapPick[RKG_VID_SHAD_ZAP_IDLE] == idle0 + 13u && Dev->Vid->ShadZapIova == 0u,
    "invalidating one entry: status 0x%08lx, table 0x%llx, shadow v2/vsi 0x%x/0x%x (want 0), cleared +%lu (want 2), zap batches "
    "+%lu (want 1: only the v2 shadow batches; VSI flushes the whole table on a ZAP verdict), idle picks +%lu (want 13 "
    "engines + the VSI pick), zapped iovas %lu (want 0: no engine runs)", st, dwn.Va[pti2],
    (v2Pt != NULL) ? v2Pt[pti2] : 0u, (vsiPt != NULL) ? vsiPt[pti2] : 0u, Dev->Vid->ShadClear - clr0,
    Dev->Vid->ShadZapBatch - bat0, Dev->Vid->ShadZapPick[RKG_VID_SHAD_ZAP_IDLE] - idle0, Dev->Vid->ShadZapIova);

  // 6. COPY_PAGE_TABLE_ENTRIES（没有进程）：立即路径真拷两项，钩子把本设备全部影子清空（此项此前还有 0x100000 一条）
  csrc.Va[0] = MCUPT_DESC_TABLE | (dataPa & MCUPT_PA_MASK);
  csrc.Va[1] = MCUPT_DESC_TABLE | ((dataPa + PAGE_SIZE) & MCUPT_PA_MASK);
  DXGK_BUILDPAGINGBUFFER_COPY_RANGE cr;
  RtlZeroMemory(&cr, sizeof cr);
  cr.NumPageTableEntries = 2u;
  cr.SrcPageTableAddress = (D3DGPU_VIRTUAL_ADDRESS)(ULONG_PTR)csrc.Va;
  cr.DstPageTableAddress = (D3DGPU_VIRTUAL_ADDRESS)(ULONG_PTR)cdst.Va;
  cr.SrcStartPteIndex = 0u;
  cr.DstStartPteIndex = 8u;
  DXGKARG_BUILDPAGINGBUFFER ca;
  RtlZeroMemory(&ca, sizeof ca);
  ca.Operation = DXGK_OPERATION_COPY_PAGE_TABLE_ENTRIES;
  ca.CopyPageTableEntries.NumRanges = 1u;
  ca.CopyPageTableEntries.pRanges = &cr;
  clr0 = Dev->Vid->ShadClear;
  bat0 = Dev->Vid->ShadZapBatch;
  idle0 = Dev->Vid->ShadZapPick[RKG_VID_SHAD_ZAP_IDLE];
  ULONG cpy0 = Dev->Vid->ShadCopyClear;
  st = RkgDxgkBuildPagingBuffer(Dev, &ca);
  KCHECK(st == STATUS_SUCCESS && cdst.Va[8] == csrc.Va[0] && cdst.Va[9] == csrc.Va[1] && v2PtOk && vsiPtOk &&
         v2Pt[LeafIdx] == 0u && vsiPt[LeafIdx] == 0u && Dev->Vid->ShadClear == clr0 + 2u &&
         Dev->Vid->ShadCopyClear == cpy0 + 2u && Dev->Vid->ShadZapBatch == bat0 + 1u &&
         Dev->Vid->ShadZapPick[RKG_VID_SHAD_ZAP_IDLE] == idle0 + 13u,
    "copy page table entries: status 0x%08lx, copied 0x%llx/0x%llx (want 0x%llx/0x%llx), both shadows cleared at 0x%llx "
    "(0x%x/0x%x), cleared +%lu (want 2), copy-clear +%lu (want 2), zap batches +%lu (want 1), idle picks +%lu (want 13)", st,
    cdst.Va[8], cdst.Va[9], csrc.Va[0], csrc.Va[1], Va, (v2Pt != NULL) ? v2Pt[LeafIdx] : 0u,
    (vsiPt != NULL) ? vsiPt[LeafIdx] : 0u, Dev->Vid->ShadClear - clr0, Dev->Vid->ShadCopyClear - cpy0,
    Dev->Vid->ShadZapBatch - bat0, Dev->Vid->ShadZapPick[RKG_VID_SHAD_ZAP_IDLE] - idle0);

  // 7. RkgVidShadRoot：根表两个来源都没有（没有 SetRootPageTable、也没观察到 lvl-3）→ 照样建目录、跳过首次填充
  PRKG_PROCESS P2 = ProcCreate(Dev, (HANDLE)(ULONG_PTR)0x6901);
  ULONG nor0 = Dev->Vid->ShadNoRoot;
  st = RkgVidShadCreate(Dev, P2);
  PUCHAR p2DirCpu = NULL;
  BOOLEAN p2DirOk = TpPage(P2->VidShadPa, &p2DirCpu);
  volatile ULONG *p2Dir = (volatile ULONG *)p2DirCpu;
  KCHECK(st == STATUS_SUCCESS && P2->VidShad != NULL && Dev->Vid->ShadNoRoot == nor0 + 1u && p2DirOk && p2Dir[0] == 0u,
    "RkgVidShadCreate with no root at all: status 0x%08lx, VidShad %p, no-root count +%lu (want 1), dir page %u, dir[0] 0x%x "
    "(want 0: the first fill was skipped)", st, P2->VidShad, Dev->Vid->ShadNoRoot - nor0, p2DirOk,
    (p2Dir != NULL) ? p2Dir[0] : 0u);

  // 8. RkgVidShadRoot 的第二个来源：SetRootPageTable 没给，但执行路径观察到了根表
  PRKG_PROCESS P3 = ProcCreate(Dev, (HANDLE)(ULONG_PTR)0x6902);
  P3->RootPaSeen = rootPa;
  sync0 = Dev->Vid->ShadSync;
  st = RkgVidShadCreate(Dev, P3);
  PUCHAR p3DirCpu = NULL;
  BOOLEAN p3DirOk = TpPage(P3->VidShadPa, &p3DirCpu);
  volatile ULONG *p3Dir = (volatile ULONG *)p3DirCpu;
  ULONG64 p3PtPa = RkgVidMmuEntPa((p3Dir != NULL) ? p3Dir[div] : 0u);
  PUCHAR p3PtCpu = NULL;
  BOOLEAN p3PtOk = TpPage(p3PtPa, &p3PtCpu);
  volatile ULONG *p3Pt = (volatile ULONG *)p3PtCpu;
  KCHECK(st == STATUS_SUCCESS && P3->VidShad != NULL && Dev->Vid->ShadSync == sync0 + 512u && p3DirOk && p3PtOk &&
         p3Pt[LeafIdx] != 0u,
    "RkgVidShadCreate with only RootPaSeen: status 0x%08lx, VidShad %p, synced +%lu (want 512: the same full leaf table), dir "
    "%u pt %u, pte 0x%x (want non-zero)", st, P3->VidShad, Dev->Vid->ShadSync - sync0, p3DirOk, p3PtOk,
    (p3Pt != NULL) ? p3Pt[LeafIdx] : 0u);

  // 9. 释放：每份影子按各自的格式还页（VSI 多一张 PTA 页）并摘下设备链；全部进程销毁之后表页缓存归零
  RkgDxgkDestroyProcess(Dev, (HANDLE)P2);
  RkgDxgkDestroyProcess(Dev, (HANDLE)P3);
  KCHECK(Dev->Vid->VidShadAll == (PVOID)P->VidShadVsi && P->VidShad != NULL && P->VidShadVsi != NULL && Dev->Vid->ShadCreate == 4u,
    "destroying the no-root and observed-root processes unlinks their shadows and leaves the first process' two on the device "
    "chain: chain %p (want the VSI shadow %p, published last), creates %lu (want 4)", Dev->Vid->VidShadAll, P->VidShadVsi,
    Dev->Vid->ShadCreate);
  RkgDxgkDestroyProcess(Dev, (HANDLE)P);
  KCHECK(Dev->Vid->VidShadAll == NULL && g_TpLive == tp0,
    "destroying the process with both shadows: device shadow chain %p (want NULL), %lu table page(s) in use (want %lu)",
    Dev->Vid->VidShadAll, g_TpLive, tp0);

  PtFree(&root);
  PtFree(&t2);
  PtFree(&t1);
  PtFree(&leaf);
  PtFree(&data);
  PtFree(&ups);
  PtFree(&dwn);
  PtFree(&csrc);
  PtFree(&cdst);
  PtFree(&nd);
  KCHECK(kshim_mem_outstanding() == out0, "all test pages are returned: %lu block(s) (want %lu)", kshim_mem_outstanding(), out0);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// =====================================================================================================================
// 14b. vmmu.c：进程销毁时的扣留链交出（RkgVidShadHandOver）——影子页不还、登记项取得那一份，引擎停下之后才还
// =====================================================================================================================
// 构造顺序：先建一份第 2 版影子（没有根表时只建目录页），再按 vid_reset.c 清队列的同一组字段登记一项扣留（引擎 0 = vdec0，
//   格式 V2，归属键 = 本进程 VM 的 RKG_VM.Seq），然后走真实的进程销毁入口 RkgDxgkDestroyProcess——它清队列之后调
//   RkgVidShadRelease，后者经 RkgVidShadHandOver 把这一份交给扣留项。断言只看公开的可观察状态：表页存活计数、设备
//   影子链、扣留链的项数与引擎归属、释放计数；不按 GpuLogWrite 的日志文本判定。
static VOID TestVidShadHoldHandOver(VOID)
{
  KmdCaseBegin("vid-shad-hold-handover");
  PGPU_DEVICE Dev = MemDevAdd();
  const ULONG tpCase0 = g_TpLive;                     // 本用例开始时的表页存活数（用例自己摆的页之外没有别的）
  PRKG_PROCESS P = ProcCreate(Dev, (HANDLE)(ULONG_PTR)0x6903);
  const ULONG tpProc = g_TpLive;                      // 进程自己的 KMD 叶表 128 张 + KMD level-1 一张（销毁时归还）
  const ULONG64 VmSeq = (P->Vm != NULL) ? P->Vm->Seq : 0ull;
  KCHECK(VmSeq != 0ull && tpProc == tpCase0 + (RKG_RESV_LEAVES + 1u),
    "process %p VM seq for the hold record: 0x%llx (want non-zero), %lu table page(s) for its KMD tables (want %lu = %lu + %u)",
    P, VmSeq, tpProc, tpCase0 + (RKG_RESV_LEAVES + 1u), tpCase0, (ULONG)(RKG_RESV_LEAVES + 1u));

  // 一份第 2 版影子：本进程还没有根表时只建目录页（HandOver 按格式 + VM 序号配对，不要求填过表）
  NTSTATUS st = RkgVidShadCreate(Dev, P);
  PVOID Shad = P->VidShad;
  ULONG tpShad = g_TpLive;
  const ULONG ShadPages = tpShad - tpProc;
  KCHECK(st == STATUS_SUCCESS && Shad != NULL && ShadPages == 1u,
    "RkgVidShadCreate: status 0x%08lx, VidShad %p, %lu table page(s) for the shadow (want 1: the directory page, no root walked)",
    st, Shad, ShadPages);

  // 扣留项：引擎 0（vdec0）用第 2 版，归属键取本进程 VM 的序号（vid_reset.c 清队列时登记的同一组字段）
  PVOID Rec = RkgVidShadHoldAlloc();
  KCHECK(Rec != NULL, "RkgVidShadHoldAlloc: %p (want non-NULL)", Rec);
  LONG put = (Rec != NULL) ? RkgVidShadHoldPut(Dev, Rec, 0u, RKG_VID_HELD_FMT_V2, VmSeq, (ULONG)(ULONG_PTR)P->Pid, 7u) : 0;
  KCHECK(put == 1 && Dev->Vid->VidShadHold == 1 && RkgVidShadHeldOn(Dev, 0u) && !RkgVidShadHeldOn(Dev, 1u),
    "RkgVidShadHoldPut(engine 0, V2, seq 0x%llx): chain %ld (want 1), VidShadHold %ld (want 1), held on engine 0 %u (want 1), "
    "engine 1 %u (want 0)", VmSeq, put, Dev->Vid->VidShadHold, RkgVidShadHeldOn(Dev, 0u), RkgVidShadHeldOn(Dev, 1u));

  // 真实的销毁入口：RkgDxgkDestroyProcess → RkgVidJobPurge → RkgVidShadRelease → RkgVidShadHandOver。
  //   进程自己的 KMD 叶表照常在销毁时归还，唯独被扣留的影子页（ShadPages 张）留在表页缓存之外
  ULONG rel0 = Dev->Vid->ShadRelease;
  RkgDxgkDestroyProcess(Dev, (HANDLE)P);
  KCHECK(Dev->Vid->VidShadAll == NULL && g_TpLive == tpCase0 + ShadPages && Dev->Vid->ShadRelease == rel0 &&
         Dev->Vid->VidShadHold == 1 && RkgVidShadHeldOn(Dev, 0u) && Rec != NULL && ((RKG_VID_SHAD_HELD *)Rec)->Shad == Shad,
    "destroy with a hold on engine 0: device shadow chain %p (want NULL), %lu table page(s) alive (want %lu = %lu + %lu shadow "
    "page(s): the process' KMD tables are back but the held shadow is not), releases %lu (want unchanged %lu), hold count %ld "
    "(want 1), held on engine 0 %u (want 1), record shad %p (want %p)", Dev->Vid->VidShadAll, g_TpLive, tpCase0 + ShadPages,
    tpCase0, ShadPages, Dev->Vid->ShadRelease, rel0, Dev->Vid->VidShadHold, RkgVidShadHeldOn(Dev, 0u),
    (Rec != NULL) ? ((RKG_VID_SHAD_HELD *)Rec)->Shad : NULL, Shad);

  // 引擎停下之后（复位成功、下电关闭分页之后）才还：同一入口摘项、把影子页与外壳还回去
  ULONG rel1 = Dev->Vid->ShadRelease;
  RkgVidShadReleaseHeldEng(Dev, 0u);
  KCHECK(g_TpLive == tpCase0 && Dev->Vid->ShadRelease == rel1 + 1u && Dev->Vid->VidShadHold == 0 &&
         !RkgVidShadHeldOn(Dev, RKG_VID_SHAD_ENG_ALL),
    "RkgVidShadReleaseHeldEng(engine 0): %lu table page(s) alive (want %lu: the held dir page is back), releases %lu (want +1 "
    "from %lu), hold count %ld (want 0), any engine still holding %u (want 0)", g_TpLive, tpCase0, Dev->Vid->ShadRelease, rel1,
    Dev->Vid->VidShadHold, RkgVidShadHeldOn(Dev, RKG_VID_SHAD_ENG_ALL));

  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// =====================================================================================================================
// 14c. 进程销毁的两步次序：先清视频作业、后还影子页表（ddi.c 的 RkgDxgkDestroyProcess，持 PagingLock）
// =====================================================================================================================
// 本进程的作业正在 vdec0 上执行（队首、VidJobBusy = 1）时销毁进程：RkgVidJobPurge 清掉这个队首、按"单元可能还在按这份
//   影子访存"登记一项扣留，随后 RkgVidShadRelease 把这一份交给扣留项，影子页不还。两步次序反过来时，还影子在先，
//   那时扣留链还是空的，影子页直接还回表页缓存，单元却还在按它访存；之后清队列登记的扣留项拿不到影子。
//   vid-shad-hold-handover 的扣留是用例自己先登记的，两种次序都过；本用例的扣留只由清队列登记，能区分次序。
static VOID TestVidShadPurgeBeforeRelease(VOID)
{
  KmdCaseBegin("vid-shad-purge-before-release");
  PGPU_DEVICE Dev = MemDevAdd();
  KmdIfaceInstall(Dev);                               // 清掉的队首补报完成（RkgReportCompleted → 回调表的上报中断）
  RkgVidJobInit(Dev);
  const ULONG tpCase0 = g_TpLive;
  PRKG_PROCESS P = ProcCreate(Dev, (HANDLE)(ULONG_PTR)0x6904);
  const ULONG tpProc = g_TpLive;
  const ULONG64 VmSeq = (P->Vm != NULL) ? P->Vm->Seq : 0ull;
  NTSTATUS st = RkgVidShadCreate(Dev, P);
  PVOID Shad = P->VidShad;
  const ULONG ShadPages = g_TpLive - tpProc;
  KCHECK(VmSeq != 0ull && st == STATUS_SUCCESS && Shad != NULL && ShadPages == 1u,
    "process %p (VM seq 0x%llx) with a version 2 shadow: status 0x%08lx, VidShad %p, %lu table page(s) (want 1)", P, VmSeq, st,
    Shad, ShadPages);

  // vdec0 的队首：本进程的作业，已经启动（T0 非 0、VidJobBusy = 1），单引擎节点（不登记上报表）
  RKG_VID_JOB_ENG *E = &Dev->Vid->Eng[RKG_VID_ENGINE_VDEC0];
  RKG_VID_JOB *J = (RKG_VID_JOB *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*J), RKG_POOL_TAG);
  KCHECK(J != NULL && E->VidJobReady != 0, "vdec0 queue ready %ld (want non-zero), job %p (want allocated)", E->VidJobReady,
    (VOID *)J);
  if (J == NULL || E->VidJobReady == 0) {
    if (J != NULL) {
      ExFreePoolWithTag(J, RKG_POOL_TAG);
    }
    RkgDxgkDestroyProcess(Dev, (HANDLE)P);
    KmdDevRemove(Dev);
    KmdCaseEnd();
    return;
  }
  RtlZeroMemory(J, sizeof(*J));
  J->FenceId = 5u;
  J->Pid = (ULONG)(ULONG_PTR)P->Pid;
  J->VmSeq = VmSeq;
  J->T0 = 1ull;
  InsertTailList(&E->VidJobs, &J->Link);
  InterlockedExchange(&E->VidQueueDepth, 1);
  InterlockedExchange(&E->VidJobBusy, 1);

  ULONG rel0 = Dev->Vid->ShadRelease;
  RkgDxgkDestroyProcess(Dev, (HANDLE)P);
  KCHECK(IsListEmpty(&E->VidJobs) && E->VidJobBusy == 0 && E->VidJobBlocked == 1,
    "the purge drops the running head: queue empty %u (want 1), VidJobBusy %ld (want 0), VidJobBlocked %ld (want 1: wait for "
    "the reset)", (UINT)IsListEmpty(&E->VidJobs), E->VidJobBusy, E->VidJobBlocked);
  KCHECK(Dev->Vid->VidShadHold == 1 && RkgVidShadHeldOn(Dev, (ULONG)RKG_VID_ENGINE_VDEC0) && Dev->Vid->VidShadHeldList != NULL &&
         ((RKG_VID_SHAD_HELD *)Dev->Vid->VidShadHeldList)->Shad == Shad && Dev->Vid->ShadRelease == rel0 &&
         g_TpLive == tpCase0 + ShadPages && Dev->Vid->VidShadAll == NULL,
    "purge before release: the hold registered by the purge takes the shadow: hold count %ld (want 1), held on vdec0 %u "
    "(want 1), record shad %p (want %p), releases %lu (want unchanged %lu), %lu table page(s) alive (want %lu = %lu + %lu "
    "held shadow page(s)), device chain %p (want NULL)", Dev->Vid->VidShadHold, RkgVidShadHeldOn(Dev, (ULONG)RKG_VID_ENGINE_VDEC0),
    (Dev->Vid->VidShadHeldList != NULL) ? ((RKG_VID_SHAD_HELD *)Dev->Vid->VidShadHeldList)->Shad : NULL, Shad,
    Dev->Vid->ShadRelease, rel0, g_TpLive, tpCase0 + ShadPages, tpCase0, ShadPages, Dev->Vid->VidShadAll);

  // 引擎复位成功之后由复位体还（这里直接调同一入口）
  RkgVidShadReleaseHeldEng(Dev, (ULONG)RKG_VID_ENGINE_VDEC0);
  KCHECK(g_TpLive == tpCase0 && Dev->Vid->VidShadHold == 0, "after RkgVidShadReleaseHeldEng(vdec0): %lu table page(s) alive "
    "(want %lu), hold count %ld (want 0)", g_TpLive, tpCase0, Dev->Vid->VidShadHold);
  InterlockedExchange(&E->VidJobBlocked, 0);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// =====================================================================================================================
// 15. paging.c：自留区页帧号升序、分页缓冲游标与 PV 虚拟机的清理计数
// =====================================================================================================================
static VOID TestPgOwnPtBufferPvVm(VOID)
{
  KmdCaseBegin("pg-own-ptbuf-pvvm");
  PGPU_DEVICE Dev = MemDevAdd();
  PRKG_PROCESS P = ProcCreate(Dev, (HANDLE)(ULONG_PTR)0x6A00);

  // 1. RkgPgOwnOpen 内部把页帧号堆排序成升序：逐页查回块内偏移，越出块与跨页都拒绝
  NTSTATUS st = RkgPgOwnOpen(Dev, 1ull << 20);
  ULONG64 bytes = RkgPgOwnBytes(Dev);
  ULONG pages = (ULONG)(bytes >> PAGE_SHIFT);
  BOOLEAN asc = TRUE, inBlock = TRUE;
  ULONG64 prev = 0ull;
  PUCHAR first = NULL;
  for (ULONG i = 0; i < pages; i++) {
    ULONG64 pa = RkgPgOwnPagePa(Dev, i);
    PUCHAR va = (PUCHAR)RkgPgOwnMap(Dev, pa, 8u);
    if (i != 0u && pa <= prev) {
      asc = FALSE;
    }
    prev = pa;
    if (va == NULL) {
      inBlock = FALSE;
    } else if (i == 0u) {
      first = va;
    } else if ((ULONG_PTR)(va - first) != (ULONG_PTR)i * PAGE_SIZE) {
      inBlock = FALSE;
    }
  }
  BOOLEAN offsetOk = (first != NULL && RkgPgOwnMap(Dev, RkgPgOwnPagePa(Dev, 0u) + 8u, 4u) == first + 8u);
  PUCHAR outside = RkgPgOwnMap(Dev, RkgPgOwnPagePa(Dev, pages - 1u) + PAGE_SIZE, 4u);
  PUCHAR across = RkgPgOwnMap(Dev, RkgPgOwnPagePa(Dev, 0u) + PAGE_SIZE - 4u, 8u);
  KCHECK(NT_SUCCESS(st) && bytes == (1ull << 20) && pages == 256u && asc && inBlock && offsetOk && outside == NULL &&
         across == NULL,
    "RkgPgOwnOpen(1 MiB): status 0x%08lx, bytes 0x%llx (%u pages), frame numbers ascending %u, page lookups in block %u, "
    "offset+8 %u, outside the block %p (want NULL), cross-page %p (want NULL)", st, bytes, pages, asc, inBlock, offsetOk,
    outside, across);
  RkgPgOwnClose(Dev);
  KCHECK(RkgPgOwnBytes(Dev) == 0ull && RkgPgOwnMap(Dev, RkgPgOwnPagePa(Dev, 0u), 4u) == NULL,
    "RkgPgOwnClose: bytes 0x%llx (want 0), lookup %p (want NULL)", RkgPgOwnBytes(Dev),
    RkgPgOwnMap(Dev, RkgPgOwnPagePa(Dev, 0u), 4u));

  // 2. RkgPgPtBufferLeave：交回时记下私有数据游标；同一游标再交一次不换批次；立即路径两个函数都不动状态
  VM_PT t;
  PtAlloc(&t);
  DXGK_PTE pte;
  RtlZeroMemory(&pte, sizeof pte);
  pte.Valid = 1u;
  pte.PageAddress = 0x0000000020000000ull >> PAGE_SHIFT;
  ULONG64 priv[PG_PRIV_BYTES / sizeof(ULONG64)];
  ULONG64 dma[PG_DMA_BYTES / sizeof(ULONG64)];
  DXGKARG_BUILDPAGINGBUFFER a;
  RtlZeroMemory(&a, sizeof a);
  a.Operation = DXGK_OPERATION_UPDATE_PAGE_TABLE;
  a.UpdatePageTable.PageTableLevel = 0u;
  a.UpdatePageTable.PageTableAddress.CpuVirtual = (PVOID)t.Va;
  a.UpdatePageTable.hProcess = (HANDLE)P;
  a.UpdatePageTable.UpdateMode = DXGK_PAGETABLEUPDATE_CPU_VIRTUAL;
  a.UpdatePageTable.pPageTableEntries = &pte;
  a.UpdatePageTable.StartIndex = BOARD_PT_IDX;
  a.UpdatePageTable.NumPageTableEntries = 1u;
  a.UpdatePageTable.Flags.Repeat = 1;
  a.UpdatePageTable.FirstPteVirtualAddress = BOARD_PT_VA;
  Dev->PgPtBufEnd = 0x1111;
  LONG64 batch0 = Dev->PgPtBatch;
  a.pDmaBuffer = dma;
  a.DmaSize = sizeof dma;
  a.pDmaBufferPrivateData = priv;
  a.DmaBufferPrivateDataSize = PG_PRIV_BYTES;
  RtlZeroMemory(priv, sizeof priv);
  RtlZeroMemory(dma, sizeof dma);
  st = RkgDxgkBuildPagingBuffer(Dev, &a);
  PVOID cursor1 = a.pDmaBufferPrivateData;
  ULONG remain1 = a.DmaBufferPrivateDataSize;
  ULONG pb = PG_PRIV_BYTES - remain1;
  ULONG db = (ULONG)(sizeof dma - a.DmaSize);
  ULONG done = PgRunStaged(Dev, priv, pb, db);
  ULONG64 leafWant = McuPtAttr(0u, 0u, 0u) | 0x0000000020000000ull;
  KCHECK(st == STATUS_SUCCESS && Dev->PgPtBufEnd == (LONG64)(ULONG_PTR)cursor1 &&
         cursor1 == (PUCHAR)priv + pb && Dev->PgPtBatch == batch0 + 1 && done == 1u && t.Va[BOARD_PT_IDX] == leafWant,
    "first record on a new buffer: status 0x%08lx, private cursor 0x%llx (want the record end %p = buffer %p + %lu bytes), batch "
    "%lld (want %lld), %lu record(s) executed, entry 0x%llx (want 0x%llx)", st, (ULONG64)Dev->PgPtBufEnd, cursor1,
    (PVOID)priv, pb, Dev->PgPtBatch, batch0 + 1, done, t.Va[BOARD_PT_IDX], leafWant);
  a.pDmaBuffer = dma;
  a.DmaSize = sizeof dma;
  a.pDmaBufferPrivateData = cursor1;
  a.DmaBufferPrivateDataSize = remain1;
  RtlZeroMemory((PUCHAR)cursor1, remain1);
  RtlZeroMemory(dma, sizeof dma);
  st = RkgDxgkBuildPagingBuffer(Dev, &a);
  PVOID cursor2 = a.pDmaBufferPrivateData;
  ULONG pb2 = remain1 - a.DmaBufferPrivateDataSize;
  ULONG db2 = (ULONG)(sizeof dma - a.DmaSize);
  done = PgRunStaged(Dev, cursor1, pb2, db2);
  KCHECK(st == STATUS_SUCCESS && Dev->PgPtBufEnd == (LONG64)(ULONG_PTR)cursor2 &&
         cursor2 == (PUCHAR)cursor1 + pb2 && Dev->PgPtBatch == batch0 + 1 && done == 1u,
    "second record on the same buffer (the cursor it handed back): status 0x%08lx, cursor 0x%llx (want %p), batch %lld (want "
    "unchanged %lld), %lu record(s)", st, (ULONG64)Dev->PgPtBufEnd, cursor2, Dev->PgPtBatch, batch0 + 1, done);
  LONG64 endBefore = Dev->PgPtBufEnd, batchBefore = Dev->PgPtBatch;
  a.pDmaBuffer = NULL;
  a.pDmaBufferPrivateData = NULL;
  st = RkgDxgkBuildPagingBuffer(Dev, &a);
  KCHECK(st == STATUS_SUCCESS && Dev->PgPtBufEnd == endBefore && Dev->PgPtBatch == batchBefore,
    "immediate record: status 0x%08lx, cursor 0x%llx and batch %lld (want unchanged 0x%llx/%lld)", st,
    (ULONG64)Dev->PgPtBufEnd, Dev->PgPtBatch, (ULONG64)endBefore, batchBefore);
  PtFree(&t);

  // 3. PV 虚拟机的清理计数：登记、组终止计数、工作者先销毁、来宾再销毁
  static const WCHAR GuestName[] = L"guest";
  PRKG_PROCESS Worker = ProcCreateEx(Dev, (HANDLE)(ULONG_PTR)0x6A01, FALSE, TRUE, TRUE, NULL, NULL, 0u);
  PRKG_PROCESS Guest = ProcCreateEx(Dev, (HANDLE)(ULONG_PTR)0x6A02, TRUE, FALSE, TRUE, (HANDLE)Worker, GuestName,
                                    RTL_NUMBER_OF(GuestName));
  LONG64 t0 = Worker->VmCleanupT0;
  GUID guid = { 0x01020304u, 0x0506u, 0x0708u, { 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10 } };
  DXGKARG_SETVIRTUALMACHINEDATA sv;
  RtlZeroMemory(&sv, sizeof sv);
  sv.hKmdVmWorkerProcess = (HANDLE)Worker;
  sv.pVmGuid = &guid;
  GUID gotGuid;
  ULONG secure = 0u;
  BOOLEAN own0 = RkgProcessVmOwnRecord(Worker, &gotGuid, &secure);
  BOOLEAN ownGuest = RkgProcessVmOwnRecord(Guest, &gotGuid, &secure);
  NTSTATUS svSt = RkgDxgkSetVirtualMachineData(Dev, &sv);
  BOOLEAN own1 = RkgProcessVmOwnRecord(Worker, &gotGuid, &secure);
  ULONG term = RkgProcessVmNoteGroupTerm(Guest, RKG_GROUP_ACTIVE, FALSE);
  ULONG left = RkgProcessVmNoteGroupTerm(Guest, RKG_GROUP_SUSPENDED, TRUE);
  ULONG none = RkgProcessVmNoteGroupTerm(Guest, RKG_GROUP_TERMINATED, FALSE);
  KCHECK(t0 == 0 && Worker->VmGuestCount == 1 && Worker->VmGuestsGone == 0 && Worker->VmGroupsTerm == 1 &&
         Worker->VmGroupsLeft == 1 && own0 == FALSE && ownGuest == FALSE && NT_SUCCESS(svSt) && Worker->VmRecorded == 1 &&
         own1 == TRUE && memcmp(&gotGuid, &guid, sizeof guid) == 0 && secure == 0u && term == RKG_PV_GROUP_TERM_DONE &&
         left == RKG_PV_GROUP_TERM_LEFT && none == RKG_PV_GROUP_TERM_NONE,
    "PV bookkeeping: T0 %lld (want 0), guests %ld gone %ld, groups terminated %ld left %ld (want 0/0 and 1/1), OwnRecord "
    "before/after guest/worker %u/%u/%u, SetVirtualMachineData 0x%08lx recorded %ld, guid match %u, term/left/none %u/%u/%u",
    t0, Worker->VmGuestCount, Worker->VmGuestsGone, Worker->VmGroupsTerm, Worker->VmGroupsLeft, own0, ownGuest, own1, svSt,
    Worker->VmRecorded, memcmp(&gotGuid, &guid, sizeof guid) == 0, term, left, none);

  RkgDxgkDestroyProcess(Dev, (HANDLE)Worker);
  LONG64 tWorker = Worker->VmCleanupT0;
  KCHECK(tWorker != 0 && Worker->VmGuestCount == 1 && Worker->VmGuestsGone == 0 && Guest->VmWorker == Worker &&
         Worker->VmGroupsTerm == 1 && Worker->VmGroupsLeft == 1,
    "worker destroyed first: cleanup T0 %lld (want non-zero), guest count %ld (want 1: the guest unlinks itself), guests gone %ld "
    "(want 0), guest VmWorker %p (want %p), groups %ld/%ld (want 1/1)", tWorker, Worker->VmGuestCount, Worker->VmGuestsGone,
    Guest->VmWorker, Worker, Worker->VmGroupsTerm, Worker->VmGroupsLeft);
  RkgProcessGet(Worker);                              // 用例临时持一个引用：来宾销毁时放掉它登记的那一个，对象在这里还活着
  RkgDxgkDestroyProcess(Dev, (HANDLE)Guest);
  KCHECK(Worker->VmGuestCount == 0 && Worker->VmGuestsGone == 1 && Worker->VmCleanupT0 == tWorker,
    "guest destroyed after the worker: worker guest count %ld (want 0), guests gone %ld (want 1), cleanup T0 %lld (want "
    "unchanged %lld: only the first destroy path records it)", Worker->VmGuestCount, Worker->VmGuestsGone,
    Worker->VmCleanupT0, tWorker);
  RkgProcessPut(Worker);

  RkgDxgkDestroyProcess(Dev, (HANDLE)P);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// =====================================================================================================================
// 16. vm.c：内核映射（进程预留区与 MCU 窗口）、PTE 属性与引用；AS 的挂起/恢复、MMU 无响应标记与故障
// =====================================================================================================================
static VOID TestVmKernelMap(VOID)
{
  KmdCaseBegin("vm-kernel-map");
  PGPU_DEVICE Dev = MemDevAdd();
  PRKG_ENGINE Eng = RkgEng(Dev);
  (VOID)GpuWinAdd(Dev);
  Dev->HwOn = TRUE;
  Dev->HwState = RK3588GPU_HW_FW_RUNNING;
  Eng->State = RKGPU_ENGINE_READY;
  Eng->GpuInfo.as_present = (uint32_t)GPU_EXPECT_AS_PRESENT;
  const ULONG64 RawPa = GPU_MMIO_PHYS + GPU_INT_BASE + INT_RAWSTAT;
  PRKG_PROCESS P = ProcCreate(Dev, (HANDLE)(ULONG_PTR)0x6B00);
  VM_PT root;
  PtAlloc(&root);
  ULONG64 rootPa = (ULONG64)MmGetPhysicalAddress((PVOID)root.Va).QuadPart;
  BOOLEAN upd = TRUE;
  RkgVmSetRoot(P->Vm, rootPa, 512, TRUE, &upd);

  RKG_BO bo;
  RtlZeroMemory(&bo, sizeof bo);
  bo.Size = 2u * PAGE_SIZE;
  bo.CreateFlags = KBO_TEST_MARK;
  PHYSICAL_ADDRESS lo, hi, skip;
  lo.QuadPart = 0;
  hi.QuadPart = (LONGLONG)((1ull << 40) - 1u);
  skip.QuadPart = 0;
  bo.Mdl = MmAllocatePagesForMdlEx(lo, hi, skip, bo.Size, MmWriteCombined, MM_ALLOCATE_FULLY_REQUIRED);
  // 前置守卫：假物理空间用尽时 MmAllocatePagesForMdlEx 回 NULL，随后 RkgVmMapKernel → RkgVmResvWrite 会拿
  //   MmGetMdlPfnArray(NULL) 直接崩。先断言，再让依赖 PFN 的子断言只在 MDL 存在时执行；失败形态是断言 FAIL。
  KCHECK(bo.Mdl != NULL, "the 2-page MDL for the kernel BO is allocated: %p (want non-NULL)", bo.Mdl);
  if (bo.Mdl == NULL) {
    RkgDxgkDestroyProcess(Dev, (HANDLE)P);
    PtFree(&root);
    GpuWinDrop(Dev);
    KmdDevRemove(Dev);
    KmdCaseEnd();
    return;
  }
  ULONG64 p0 = (bo.Mdl != NULL) ? ((ULONG64)MmGetMdlPfnArray(bo.Mdl)[0] << PAGE_SHIFT) : 0ull;
  ULONG64 p1 = (bo.Mdl != NULL) ? ((ULONG64)MmGetMdlPfnArray(bo.Mdl)[1] << PAGE_SHIFT) : 0ull;

  // 1. 未绑 AS：写本进程预留区的 KMD 叶表，不碰硬件；属性 = RkgKboPteAttr(READONLY|NOEXEC)
  const ULONG flags1 = RKG_KBO_READONLY | RKG_KBO_NOEXEC;
  CSF_U64 attr1 = McuPtAttr(1u, 1u, 1u);
  ULONG64 gva = 0ull;
  LONG map0 = RkgDiagReadPg(Dev, RKG_PGC_KOBJ_MAP);
  kshim_mmio_trace_clear();
  NTSTATUS st = RkgVmMapKernel(Eng, P->Vm, &bo, flags1, &gva);
  BOOLEAN rangeOk = (BOOLEAN)(gva >= P->ResvStart && gva - P->ResvStart < P->ResvSize);
  ULONG slot = rangeOk ? (ULONG)((gva - P->ResvStart) / RKG_RESV_LEAF_SPAN) : 0u;
  ULONG idx = rangeOk ? (ULONG)(((gva - P->ResvStart) % RKG_RESV_LEAF_SPAN) >> PAGE_SHIFT) : 0u;
  KCHECK(st == STATUS_SUCCESS && gva >= P->ResvStart && gva - P->ResvStart < P->ResvSize && (gva & (PAGE_SIZE - 1u)) == 0ull &&
         rangeOk && idx == 0u && slot < RKG_RESV_LEAVES && bo.Ref == 1 && RkgDiagReadPg(Dev, RKG_PGC_KOBJ_MAP) == map0 + 1 &&
         P->LeafCpu[slot][idx] == (attr1 | (p0 & MCUPT_PA_MASK)) &&
         P->LeafCpu[slot][idx + 1u] == (attr1 | (p1 & MCUPT_PA_MASK)) && kshim_mmio_trace_count() == 0u,
    "RkgVmMapKernel into the kernel reservation: status 0x%08lx, va 0x%llx (slot %u idx %u), bo ref %ld (want 1), kobj_map +%ld "
    "(want 1), pte[%u] 0x%llx pte[%u] 0x%llx (want 0x%llx/0x%llx), %lu MMIO access(es) (want 0)", st, gva, slot, idx, bo.Ref,
    RkgDiagReadPg(Dev, RKG_PGC_KOBJ_MAP) - map0, idx, P->LeafCpu[slot][idx], idx + 1u, P->LeafCpu[slot][idx + 1u],
    attr1 | (p0 & MCUPT_PA_MASK), attr1 | (p1 & MCUPT_PA_MASK), kshim_mmio_trace_count());

  // 2. 解除：叶表清 0、引用放回
  LONG unmap0 = RkgDiagReadPg(Dev, RKG_PGC_KOBJ_UNMAP);
  RkgVmUnmapKernel(Eng, P->Vm, gva, bo.Size);
  KCHECK(P->LeafCpu[slot][idx] == 0ull && P->LeafCpu[slot][idx + 1u] == 0ull && bo.Ref == 0 &&
         RkgDiagReadPg(Dev, RKG_PGC_KOBJ_UNMAP) == unmap0 + 1,
    "RkgVmUnmapKernel from the reservation: pte %u/%u = 0x%llx/0x%llx (want 0), bo ref %ld (want 0), kobj_unmap +%ld (want 1)",
    idx, idx + 1u, P->LeafCpu[slot][idx], P->LeafCpu[slot][idx + 1u], bo.Ref, RkgDiagReadPg(Dev, RKG_PGC_KOBJ_UNMAP) - unmap0);

  // 3. 绑 AS 之后映射：LOCK → 清缓存 → UNLOCK；属性换成不共享、非缓存
  RkgHwGateShared(Eng);
  NTSTATUS asSt = RkgVmActive(P->Vm);
  RkgHwGateRelease(Eng);
  KCHECK(asSt == STATUS_SUCCESS && P->Vm->AsId == 1 && P->Vm->ActiveCnt == 1 && Eng->As[1].Vm == P->Vm,
    "RkgVmActive before the mapped test: status 0x%08lx, AsId %ld (want 1), ActiveCnt %ld (want 1), slot vm %p",
    asSt, P->Vm->AsId, P->Vm->ActiveCnt, Eng->As[1].Vm);
  const ULONG flags2 = RKG_KBO_UNCACHED | RKG_KBO_NONSHARE;
  CSF_U64 attr2 = McuPtAttrNonShareable(McuPtAttr(0u, 0u, 0u));
  ULONG64 gva2 = 0ull;
  kshim_mmio_poke32(RawPa, GPU_IRQ_CLEAN_CACHES_COMPLETED);
  kshim_mmio_trace_clear();
  st = RkgVmMapKernel(Eng, P->Vm, &bo, flags2, &gva2);
  ULONG lockW = MmioFindWriteVal(GPU_MMIO_PHYS + AS_COMMAND(1), 2u, 0u);
  ULONG flushW = (lockW != MAXULONG) ? MmioFindWriteVal(GPU_MMIO_PHYS + GPU_CMD, GPU_FLUSH_CLEAN_INV, lockW) : MAXULONG;
  ULONG unlockW = (flushW != MAXULONG) ? MmioFindWriteVal(GPU_MMIO_PHYS + AS_COMMAND(1), 3u, flushW) : MAXULONG;
  BOOLEAN rangeOk2 = (BOOLEAN)(gva2 >= P->ResvStart && gva2 - P->ResvStart < P->ResvSize);
  ULONG slot2 = rangeOk2 ? (ULONG)((gva2 - P->ResvStart) / RKG_RESV_LEAF_SPAN) : 0u;
  ULONG idx2 = rangeOk2 ? (ULONG)(((gva2 - P->ResvStart) % RKG_RESV_LEAF_SPAN) >> PAGE_SHIFT) : 0u;
  KCHECK(st == STATUS_SUCCESS && P->Vm->AsId == 1 && bo.Ref == 1 && lockW != MAXULONG && flushW != MAXULONG &&
         unlockW != MAXULONG && rangeOk2 && P->LeafCpu[slot2][idx2] == (attr2 | (p0 & MCUPT_PA_MASK)),
    "RkgVmMapKernel with an active AS: status 0x%08lx, AsId %ld, bo ref %ld (want 1), LOCK #%ld < GPU_CMD flush #%ld < UNLOCK "
    "#%ld, pte 0x%llx (want 0x%llx)", st, P->Vm->AsId, bo.Ref, (LONG)(lockW == MAXULONG ? -1 : (LONG)lockW),
    (LONG)(flushW == MAXULONG ? -1 : (LONG)flushW), (LONG)(unlockW == MAXULONG ? -1 : (LONG)unlockW), P->LeafCpu[slot2][idx2],
    attr2 | (p0 & MCUPT_PA_MASK));
  kshim_mmio_poke32(RawPa, GPU_IRQ_CLEAN_CACHES_COMPLETED);
  kshim_mmio_trace_clear();
  RkgVmUnmapKernel(Eng, P->Vm, gva2, bo.Size);
  lockW = MmioFindWriteVal(GPU_MMIO_PHYS + AS_COMMAND(1), 2u, 0u);
  flushW = (lockW != MAXULONG) ? MmioFindWriteVal(GPU_MMIO_PHYS + GPU_CMD, GPU_FLUSH_CLEAN_INV, lockW) : MAXULONG;
  unlockW = (flushW != MAXULONG) ? MmioFindWriteVal(GPU_MMIO_PHYS + AS_COMMAND(1), 3u, flushW) : MAXULONG;
  KCHECK(P->LeafCpu[slot2][idx2] == 0ull && bo.Ref == 0 && lockW != MAXULONG && flushW != MAXULONG && unlockW != MAXULONG,
    "RkgVmUnmapKernel with an active AS: pte 0x%llx (want 0), bo ref %ld (want 0), LOCK #%ld < flush #%ld < UNLOCK #%ld",
    P->LeafCpu[slot2][idx2], bo.Ref, (LONG)(lockW == MAXULONG ? -1 : (LONG)lockW),
    (LONG)(flushW == MAXULONG ? -1 : (LONG)flushW), (LONG)(unlockW == MAXULONG ? -1 : (LONG)unlockW));

  // 4. GPU 可能仍在运行（BROKEN）：两条路径都只回 STATUS_DEVICE_NOT_READY 并计一次 kobj_fail
  Dev->HwState = RK3588GPU_HW_BROKEN;
  LONG fail0 = RkgDiagReadPg(Dev, RKG_PGC_KOBJ_FAIL);
  gva = 0xDEAD0000ull;
  NTSTATUS stMcu = RkgVmMapKernel(Eng, NULL, &bo, flags1, &gva);
  NTSTATUS stRes = RkgVmMapKernel(Eng, P->Vm, &bo, flags1, &gva);
  KCHECK(stMcu == STATUS_DEVICE_NOT_READY && stRes == STATUS_DEVICE_NOT_READY && gva == 0ull &&
         bo.Ref == 0 && RkgDiagReadPg(Dev, RKG_PGC_KOBJ_FAIL) == fail0 + 2,
    "RkgVmMapKernel with the GPU possibly running: mcu path 0x%08lx, reservation path 0x%08lx (want STATUS_DEVICE_NOT_READY), "
    "va 0x%llx (want 0), bo ref %ld (want 0), kobj_fail +%ld (want 2)", stMcu, stRes, gva, bo.Ref,
    RkgDiagReadPg(Dev, RKG_PGC_KOBJ_FAIL) - fail0);
  Dev->HwState = RK3588GPU_HW_FW_RUNNING;

  // 5. MCU 内核窗口：GPU 已停（HALTED），只改 AS0 的内存表，不读写 AS 寄存器
  PUCHAR Pool = (PUCHAR)ExAllocatePool2(POOL_FLAG_NON_PAGED, 32u * PAGE_SIZE, RKG_POOL_TAG);
  KCHECK(Pool != NULL, "the fake contiguous pool for AS0 is allocated: %p", Pool);
  if (Pool != NULL) {
    RtlZeroMemory(Pool, 32u * PAGE_SIZE);
  }
  Dev->Pool.Va = Pool;
  Dev->Pool.Pa = 0x0000000014000000ull;
  Dev->Pool.Size = 32u * PAGE_SIZE;
  Dev->Pool.Used = 0;
  NTSTATUS muSt = GpuMmuInit(Dev);
  Dev->HwOn = FALSE;
  Dev->HwState = RK3588GPU_HW_FW_LOADED;
  kshim_mmio_trace_clear();
  ULONG64 mgva = 0ull;
  stMcu = RkgVmMapKernel(Eng, NULL, &bo, flags1, &mgva);
  CSF_U64 mDesc[MCUPT_LEVELS];
  CSF_U32 mLv = 0u;
  CSF_U64 mPa = 0ull;
  int mRc = McuPtWalk(&Dev->Mmu.Pt, mgva, mDesc, &mLv, &mPa);
  KCHECK(muSt == STATUS_SUCCESS && stMcu == STATUS_SUCCESS && mgva >= 0x0000000004200000ull && mgva < 0x0000000008000000ull &&
         mRc == MCUPT_OK && mPa == p0 && mDesc[MCUPT_LEVELS - 1u] == (attr1 | (p0 & MCUPT_PA_MASK)) && bo.Ref == 1 &&
         kshim_mmio_trace_count() == 0u,
    "RkgVmMapKernel into the MCU window: AS0 init 0x%08lx, status 0x%08lx, va 0x%llx (want inside [0x%llx, 0x%llx)), walk %d/%u "
    "pa 0x%llx l3 0x%llx (want 0/4/0x%llx/0x%llx), bo ref %ld, %lu MMIO access(es) (want 0)", muSt, stMcu, mgva,
    0x0000000004200000ull, 0x0000000008000000ull, mRc, mLv, mPa, mDesc[MCUPT_LEVELS - 1u], p0, attr1 | (p0 & MCUPT_PA_MASK), bo.Ref,
    kshim_mmio_trace_count());
  RkgVmUnmapKernel(Eng, NULL, mgva, bo.Size);
  mRc = McuPtWalk(&Dev->Mmu.Pt, mgva, mDesc, &mLv, &mPa);
  KCHECK(mRc != MCUPT_OK && mDesc[MCUPT_LEVELS - 1u] == 0ull && bo.Ref == 0,
    "RkgVmUnmapKernel from the MCU window: walk rc %d (want non-OK), l3 0x%llx (want 0), bo ref %ld (want 0)", mRc,
    mDesc[MCUPT_LEVELS - 1u], bo.Ref);

  if (Eng->McuWinAlloc != NULL) {
    ExFreePoolWithTag(Eng->McuWinAlloc, RKG_POOL_TAG);   // 拆除时 gem.c 的 RkgGemEngineCleanup 做同样的事
    Eng->McuWinAlloc = NULL;
  }
  RkgDxgkDestroyProcess(Dev, (HANDLE)P);
  RtlZeroMemory(&Dev->Mmu, sizeof Dev->Mmu);
  RtlZeroMemory(&Dev->Pool, sizeof Dev->Pool);
  if (Pool != NULL) {
    ExFreePoolWithTag(Pool, RKG_POOL_TAG);
  }
  if (bo.Mdl != NULL) {
    MmFreePagesFromMdl(bo.Mdl);
    ExFreePool(bo.Mdl);
  }
  PtFree(&root);
  GpuWinDrop(Dev);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

static VOID TestVmAsSuspendResume(VOID)
{
  KmdCaseBegin("vm-as-suspend-resume");
  PGPU_DEVICE Dev = MemDevAdd();
  PRKG_ENGINE Eng = RkgEng(Dev);
  (VOID)GpuWinAdd(Dev);
  Dev->HwOn = TRUE;
  Dev->HwState = RK3588GPU_HW_FW_RUNNING;
  Eng->State = RKGPU_ENGINE_READY;
  Eng->GpuInfo.as_present = (uint32_t)GPU_EXPECT_AS_PRESENT;
  const ULONG64 RawPa = GPU_MMIO_PHYS + GPU_INT_BASE + INT_RAWSTAT;
  PRKG_PROCESS P[3];
  VM_PT roots[3];
  ULONG64 rootPa[3];
  for (ULONG i = 0; i < 3u; i++) {
    P[i] = ProcCreate(Dev, (HANDLE)(ULONG_PTR)(0x6C00 + i));
    PtAlloc(&roots[i]);
    rootPa[i] = (ULONG64)MmGetPhysicalAddress((PVOID)roots[i].Va).QuadPart;
    BOOLEAN upd = TRUE;
    RkgVmSetRoot(P[i]->Vm, rootPa[i], 512, TRUE, &upd);
  }
  RkgHwGateShared(Eng);
  BOOLEAN bindOk = TRUE;
  for (ULONG i = 0; i < 2u; i++) {
    NTSTATUS st = RkgVmActive(P[i]->Vm);
    if (st != STATUS_SUCCESS || P[i]->Vm->AsId != (LONG)i + 1 || Eng->As[i + 1].Vm != P[i]->Vm) bindOk = FALSE;
  }
  RkgHwGateRelease(Eng);
  KCHECK(bindOk && Eng->UserAsUsed == 2 && Eng->AsAllocMask == 0x7u,
    "two VMs bound: ok %u, UserAsUsed %ld (want 2), AsAllocMask 0x%x (want 0x7)", bindOk, Eng->UserAsUsed, Eng->AsAllocMask);

  // 1. RkgVmSuspendAllAs：逐个 AS 置 UNMAPPED 并解绑；返回解绑的槽数
  kshim_mmio_poke32(RawPa, GPU_IRQ_CLEAN_CACHES_COMPLETED);
  kshim_mmio_trace_clear();
  RkgHwGateExclusive(Eng);
  ULONG un = RkgVmSuspendAllAs(Eng);
  RkgHwGateRelease(Eng);
  BOOLEAN slotsClear = TRUE;
  for (ULONG a = 1u; a < GPU_AS_COUNT; a++) {
    if (Eng->As[a].Vm != NULL) slotsClear = FALSE;
  }
  KCHECK(un == 2u && slotsClear && Eng->AsAllocMask == 1u && Eng->UserAsUsed == 0 && P[0]->Vm->AsId == -1 &&
         P[1]->Vm->AsId == -1 && P[0]->Vm->ActiveCnt == 0 && P[1]->Vm->ActiveCnt == 0,
    "RkgVmSuspendAllAs: unbound %lu (want 2), slots clear %u, AsAllocMask 0x%x (want 1), UserAsUsed %ld (want 0), Vm AsId "
    "%ld/%ld (want -1), ActiveCnt %ld/%ld (want 0)", un, slotsClear, Eng->AsAllocMask, Eng->UserAsUsed, P[0]->Vm->AsId,
    P[1]->Vm->AsId, P[0]->Vm->ActiveCnt, P[1]->Vm->ActiveCnt);

  // 2. RkgVmResumeAllAs：挂起没走完留下的残槽被清掉；分配掩码只剩 AS0
  Eng->As[3].Vm = P[0]->Vm;
  P[0]->Vm->AsId = 3;
  Eng->AsAllocMask |= 1u << 3;
  InterlockedIncrement(&Eng->UserAsUsed);
  RkgVmResumeAllAs(Eng);
  KCHECK(Eng->As[3].Vm == NULL && P[0]->Vm->AsId == -1 && Eng->AsAllocMask == 1u && Eng->UserAsUsed == 0,
    "RkgVmResumeAllAs with a residual slot: As[3].Vm %p (want NULL), Vm AsId %ld (want -1), AsAllocMask 0x%x (want 1), "
    "UserAsUsed %ld (want 0)", Eng->As[3].Vm, P[0]->Vm->AsId, Eng->AsAllocMask, Eng->UserAsUsed);

  // 3. MMU 无响应标记：标记期间 AS 命令被跳过（不写 AS_COMMAND），收回全部 AS 时清标记，之后重新启用写入寄存器
  Dev->MmuWait.Stuck = 1u;
  Dev->MmuWait.StuckAs = 2u;
  Dev->MmuWait.StuckCmd = 2u;
  Dev->MmuWait.StuckAfter = 1u;
  Dev->MmuWait.StuckStatus = 0x00000011u;
  Dev->MmuWait.Skipped = 4u;
  Dev->MmuWait.Episodes = 1u;
  kshim_mmio_trace_clear();
  RkgHwGateShared(Eng);
  NTSTATUS st = RkgVmActive(P[1]->Vm);
  RkgHwGateRelease(Eng);
  ULONG cmdW = MmioCountWriteVal(GPU_MMIO_PHYS + AS_COMMAND(1), 1ull);
  KCHECK(st == RKG_ST_MMU_SKIPPED && P[1]->Vm->AsId == 1 && Dev->MmuWait.Skipped == 5u && Dev->MmuWait.Episodes == 1u &&
         cmdW == 0u,
    "RkgVmActive with the MMU marked unresponsive: status 0x%08lx (want RKG_ST_MMU_SKIPPED 0x%08lx), AsId %ld (want 1), skipped "
    "%lu (want 5), episodes %lu (want 1), AS_COMMAND writes %lu (want 0)", st, RKG_ST_MMU_SKIPPED, P[1]->Vm->AsId,
    Dev->MmuWait.Skipped, Dev->MmuWait.Episodes, cmdW);
  RkgHwGateExclusive(Eng);
  RkgVmReleaseAllAs(Eng, FALSE);
  RkgHwGateRelease(Eng);
  slotsClear = TRUE;
  for (ULONG a = 1u; a < GPU_AS_COUNT; a++) {
    if (Eng->As[a].Vm != NULL) slotsClear = FALSE;
  }
  KCHECK(Dev->MmuWait.Stuck == 0u && Dev->MmuWait.StuckAs == 0u && Dev->MmuWait.Skipped == 0u && slotsClear &&
         Eng->AsAllocMask == 1u,
    "RkgVmReleaseAllAs(FALSE) cleared the MMU mark: Stuck %lu, StuckAs %lu, Skipped %lu (want all 0), slots clear %u, AsAllocMask "
    "0x%x", Dev->MmuWait.Stuck, Dev->MmuWait.StuckAs, Dev->MmuWait.Skipped, slotsClear, Eng->AsAllocMask);
  kshim_mmio_poke32(RawPa, GPU_IRQ_CLEAN_CACHES_COMPLETED);
  kshim_mmio_trace_clear();
  RkgHwGateShared(Eng);
  st = RkgVmActive(P[1]->Vm);
  RkgHwGateRelease(Eng);
  KCHECK(st == STATUS_SUCCESS && P[1]->Vm->AsId == 1 && GpuRegIs64(AS_TRANSTAB(1), rootPa[1]) &&
         GpuRegIs32(AS_COMMAND(1), AS_COMMAND_UPDATE),
    "RkgVmActive after the mark was cleared: status 0x%08lx, AsId %ld (want 1), TRANSTAB 0x%llx (want 0x%llx), AS_COMMAND 0x%x "
    "(want UPDATE)", st, P[1]->Vm->AsId, kshim_mmio_peek32(GPU_MMIO_PHYS + AS_TRANSTAB(1)), rootPa[1],
    kshim_mmio_peek32(GPU_MMIO_PHYS + AS_COMMAND(1)));

  // 4. RkgSchedHandleMmuFaults：用户 AS 页错误写进出参、置 VM 的故障字段并停用该 AS；收 AS 时 RkgVmAsOff 跳过第二次停用
  kshim_mmio_poke32(GPU_MMIO_PHYS + AS_FAULTSTATUS(1), 0x047002C2u);
  MmioPoke64(GPU_MMIO_PHYS + AS_FAULTADDRESS(1), 0x0000000012345000ull);
  kshim_mmio_poke32(RawPa, GPU_IRQ_CLEAN_CACHES_COMPLETED);
  kshim_mmio_trace_clear();
  RKG_FAULT_INFO F[GPU_AS_COUNT];
  RtlZeroMemory(F, sizeof F);
  ULONG n = 0u;
  RkgSchedHandleMmuFaults(Eng, 1u << 1, F, &n);
  ULONG updW = MmioFindWriteVal(GPU_MMIO_PHYS + AS_COMMAND(1), 1u, 0u);
  KCHECK(n == 1u && F[0].As == 1u && F[0].Status == 0x047002C2u && F[0].Addr == 0x0000000012345000ull &&
         F[0].VmId == P[1]->Vm->Id && F[0].hDxgkProcess == (HANDLE)(ULONG_PTR)0x6C01 &&
         P[1]->Vm->UnhandledFault == TRUE && P[1]->Vm->PfFaultVa == 0x0000000012345000ull &&
         GpuRegIs64(AS_TRANSTAB(1), 0ull) && GpuRegIs64(AS_TRANSCFG(1), MCUPT_TRANSCFG_UNMAPPED) && updW != MAXULONG,
    "RkgSchedHandleMmuFaults(AS1): %lu fault(s), As %lu status 0x%08x addr 0x%llx (want 1/1/0x047002c2/0x12345000), vm id %lu (want "
    "%lu), hDxgkProcess %p (want %p), VM unhandled %u pf va 0x%llx, AS TRANSTAB 0x%llx TRANSCFG 0x%x, UPDATE #%ld", n, F[0].As,
    F[0].Status, F[0].Addr, F[0].VmId, P[1]->Vm->Id, F[0].hDxgkProcess, (HANDLE)(ULONG_PTR)0x6C01, P[1]->Vm->UnhandledFault,
    P[1]->Vm->PfFaultVa, kshim_mmio_peek32(GPU_MMIO_PHYS + AS_TRANSTAB(1)), kshim_mmio_peek32(GPU_MMIO_PHYS + AS_TRANSCFG(1)),
    (LONG)(updW == MAXULONG ? -1 : (LONG)updW));
  kshim_mmio_trace_clear();
  RkgHwGateExclusive(Eng);
  RkgVmReleaseAllAs(Eng, TRUE);
  RkgHwGateRelease(Eng);
  ULONG upd2 = MmioCountWriteVal(GPU_MMIO_PHYS + AS_COMMAND(1), 1ull);
  ULONG fl2 = MmioCountWriteVal(GPU_MMIO_PHYS + GPU_CMD, GPU_FLUSH_CLEAN_INV);
  slotsClear = TRUE;
  for (ULONG a = 1u; a < GPU_AS_COUNT; a++) {
    if (Eng->As[a].Vm != NULL) slotsClear = FALSE;
  }
  KCHECK(upd2 == 0u && fl2 == 0u && slotsClear && Eng->AsAllocMask == 1u && Eng->UserAsUsed == 0 && P[1]->Vm->AsId == -1,
    "RkgVmReleaseAllAs(TRUE) after the fault: AS_COMMAND writes %lu, GPU_CMD flush writes %lu (want 0/0: the AS was already off), "
    "slots clear %u, AsAllocMask 0x%x (want 1), UserAsUsed %ld (want 0), Vm AsId %ld (want -1)", upd2, fl2, slotsClear,
    Eng->AsAllocMask, Eng->UserAsUsed, P[1]->Vm->AsId);

  for (ULONG i = 0; i < 3u; i++) {
    RkgDxgkDestroyProcess(Dev, (HANDLE)P[i]);
    PtFree(&roots[i]);
  }
  GpuWinDrop(Dev);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// =====================================================================================================================
// 17. pg_hooks.h：分页钩子表 RKG_PG_HOOKS（vm.c / paging.c 调上层只经 AddDevice 登记的表）
// =====================================================================================================================
// 表由 device.c 的 AddDevice 登记一份静态常量表（pg_hooks.h），vm.c 与 paging.c 不再点名调用调度、视频、显示与分配簿记。
// 函数指针按整数转成 %p 的实参（函数指针与数据指针之间直接转换是编译器扩展，/W4 报 C4152）
#define PG_FNP(f) ((VOID *)(ULONG_PTR)(f))

// pg-hooks-table 核登记：经 KmdDevAdd 建的设备上表指针非空、9 项逐个就是原来点名调用的那个函数。
static VOID TestPgHooksTable(VOID)
{
  KmdCaseBegin("pg-hooks-table");
  PGPU_DEVICE Dev = KmdDevAdd();
  const RKG_PG_HOOKS *H = Dev->PgHooks;
  KCHECK(H != NULL, "AddDevice registers the paging hook table: Dev->PgHooks = %p (want non-NULL)", (const VOID *)H);
  if (H != NULL) {
    KCHECK(H->ResetRequest == &RkgResetRequest && H->ResetRequest != NULL,
      "PgHooks->ResetRequest = %p (want reset.c RkgResetRequest %p)", PG_FNP(H->ResetRequest), PG_FNP(&RkgResetRequest));
    KCHECK(H->VmUnlinked == &RkgGroupVmUnlinked && H->VmUnlinked != NULL,
      "PgHooks->VmUnlinked = %p (want group.c RkgGroupVmUnlinked %p)", PG_FNP(H->VmUnlinked), PG_FNP(&RkgGroupVmUnlinked));
    KCHECK(H->GroupsTerm == &RkgGroupsOfVmTerminate && H->GroupsTerm != NULL,
      "PgHooks->GroupsTerm = %p (want group.c RkgGroupsOfVmTerminate %p)", PG_FNP(H->GroupsTerm),
      PG_FNP(&RkgGroupsOfVmTerminate));
    KCHECK(H->FenceRecExec == &RkgHwqFenceRecExecute && H->FenceRecExec != NULL,
      "PgHooks->FenceRecExec = %p (want hwq.c RkgHwqFenceRecExecute %p)", PG_FNP(H->FenceRecExec),
      PG_FNP(&RkgHwqFenceRecExecute));
    KCHECK(H->VidShadSync == &RkgVidShadHook && H->VidShadSync != NULL,
      "PgHooks->VidShadSync = %p (want vmmu.c RkgVidShadHook %p)", PG_FNP(H->VidShadSync), PG_FNP(&RkgVidShadHook));
    KCHECK(H->AperturePa == &RkgVopMmuAperturePa && H->AperturePa != NULL,
      "PgHooks->AperturePa = %p (want vopmmu.c RkgVopMmuAperturePa %p)", PG_FNP(H->AperturePa), PG_FNP(&RkgVopMmuAperturePa));
    KCHECK(H->Aperture == &RkgDispPagingAperture && H->Aperture != NULL,
      "PgHooks->Aperture = %p (want dispout_core.c RkgDispPagingAperture %p)", PG_FNP(H->Aperture),
      PG_FNP(&RkgDispPagingAperture));
    KCHECK(H->AllocQuery == &RkgAllocQuery && H->AllocQuery != NULL,
      "PgHooks->AllocQuery = %p (want alloc.c RkgAllocQuery %p)", PG_FNP(H->AllocQuery), PG_FNP(&RkgAllocQuery));
    KCHECK(H->AllocResidency == &RkgAllocNoteResidency && H->AllocResidency != NULL,
      "PgHooks->AllocResidency = %p (want alloc.c RkgAllocNoteResidency %p)", PG_FNP(H->AllocResidency),
      PG_FNP(&RkgAllocNoteResidency));
  }
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

// pg-hooks-route 核分派：把 Dev->PgHooks 临时换成记录表（记次数与实参；排复位、写栅栏记录与驻留簿记只记不转，其余转调原表），
// 走真实入口——清缓存超时（RkgFlushCaches）、分页命令表里的一条写栅栏记录（RkgPagingExecute）、NOTIFY_RESIDENCY 与
// MAP_APERTURE_SEGMENT（RkgDxgkBuildPagingBuffer）、段 1 页表项的叶级 UPDATE（RkgPgPtePa 的光圈换算）、PV 虚拟机进程的
// 工作者先销毁、来宾后销毁（RkgPvVmWorkerCleanup / RkgPvVmGuestTeardown 的组终止）——逐项核到了表里。组终止本身（真有组时
// 收组）由 test_kmd_sched 的 sched-group-held-vm-close 直接调 RkgGroupsOfVmTerminate 核，登记是否指向它由 pg-hooks-table 核。
typedef struct {
  const RKG_PG_HOOKS *Orig;
  ULONG       Reset;        PRKG_ENGINE ResetEng;   ULONG ResetReason;
  ULONG       Fence;        PGPU_DEVICE FenceDev;   PCSTR FenceKind;  const VOID *FenceSrc; ULONG64 FenceId;
  const VOID *FencePayload; ULONG FenceBytes;
  ULONG       Res;          PGPU_DEVICE ResDev;     HANDLE ResAlloc;  BOOLEAN ResResident;  ULONG ResSeg;  ULONG64 ResAddr;
  ULONG       Ap;           VOID *ApDev;            VOID *ApArgs;     int32_t ApSeq;        uint32_t ApIsMap;
  ULONG       ApPa;         uint64_t ApPaPage;      uint32_t ApPaRet;
  ULONG       Query;
  ULONG       Shad;
  ULONG       Term;         PRKG_ENGINE TermEng;    RKG_VM *TermVm;
} PG_HOOK_REC;
static PG_HOOK_REC g_PgRec;

static VOID RecResetRequest(PRKG_ENGINE Eng, ULONG Reason)
{
  g_PgRec.Reset++;
  g_PgRec.ResetEng = Eng;
  g_PgRec.ResetReason = Reason;
}

static VOID RecVmUnlinked(struct _RKG_ENGINE *Eng, RKG_VM *Vm, PULONG Suspended, PULONG KeptBusy, PULONG KeptOther)
{
  g_PgRec.Orig->VmUnlinked(Eng, Vm, Suspended, KeptBusy, KeptOther);
}

static VOID RecGroupsTerm(struct _RKG_ENGINE *Eng, RKG_VM *Vm)
{
  g_PgRec.Term++;
  g_PgRec.TermEng = Eng;
  g_PgRec.TermVm = Vm;
  g_PgRec.Orig->GroupsTerm(Eng, Vm);
}

static NTSTATUS RecFenceRecExec(PGPU_DEVICE Dev, PCSTR SrcKind, const VOID *Src, ULONG64 SubmitId, const VOID *Payload,
                                ULONG Bytes)
{
  g_PgRec.Fence++;
  g_PgRec.FenceDev = Dev;
  g_PgRec.FenceKind = SrcKind;
  g_PgRec.FenceSrc = Src;
  g_PgRec.FenceId = SubmitId;
  g_PgRec.FencePayload = Payload;
  g_PgRec.FenceBytes = Bytes;
  return STATUS_SUCCESS;
}

static VOID RecVidShadSync(PGPU_DEVICE Dev, PRKG_PROCESS P, UINT32 Op, ULONG64 FirstVa, UINT32 Count, UINT32 Level,
                           const volatile ULONG64 *Tab, UINT32 StartIndex, const VOID *Src, const VOID *Dst)
{
  g_PgRec.Shad++;
  g_PgRec.Orig->VidShadSync(Dev, P, Op, FirstVa, Count, Level, Tab, StartIndex, Src, Dst);
}

static uint32_t RecAperturePa(uint64_t PageAddress, uint64_t *Pa, const char **Why)
{
  g_PgRec.ApPa++;
  g_PgRec.ApPaPage = PageAddress;
  g_PgRec.ApPaRet = g_PgRec.Orig->AperturePa(PageAddress, Pa, Why);
  return g_PgRec.ApPaRet;
}

static void RecAperture(void *Dev, void *Args, int32_t OpSeq, uint32_t IsMap)
{
  g_PgRec.Ap++;
  g_PgRec.ApDev = Dev;
  g_PgRec.ApArgs = Args;
  g_PgRec.ApSeq = OpSeq;
  g_PgRec.ApIsMap = IsMap;
  g_PgRec.Orig->Aperture(Dev, Args, OpSeq, IsMap);
}

static BOOLEAN RecAllocQuery(PGPU_DEVICE Dev, HANDLE hAllocation, struct _RKG_ALLOC_INFO *Info)
{
  g_PgRec.Query++;
  return g_PgRec.Orig->AllocQuery(Dev, hAllocation, Info);
}

static BOOLEAN RecAllocResidency(PGPU_DEVICE Dev, HANDLE hAllocation, BOOLEAN Resident, ULONG SegmentId, ULONG64 PhysicalAddress)
{
  g_PgRec.Res++;
  g_PgRec.ResDev = Dev;
  g_PgRec.ResAlloc = hAllocation;
  g_PgRec.ResResident = Resident;
  g_PgRec.ResSeg = SegmentId;
  g_PgRec.ResAddr = PhysicalAddress;
  return FALSE;
}

static const RKG_PG_HOOKS kPgRecHooks = {
  RecResetRequest, RecVmUnlinked, RecGroupsTerm, RecFenceRecExec, RecVidShadSync, RecAperturePa, RecAperture, RecAllocQuery,
  RecAllocResidency,
};

static VOID TestPgHooksRoute(VOID)
{
  KmdCaseBegin("pg-hooks-route");
  PGPU_DEVICE Dev = MemDevAdd();
  PRKG_ENGINE Eng = RkgEng(Dev);
  (VOID)GpuWinAdd(Dev);
  RtlZeroMemory(&g_PgRec, sizeof g_PgRec);
  g_PgRec.Orig = Dev->PgHooks;
  Dev->PgHooks = &kPgRecHooks;

  // 1. 清缓存超时（RawPa 写 0，完成位始终不出现）：RkgFlushCaches 经 ResetRequest 排一次复位，原因 FLUSH_TIMEOUT
  kshim_mmio_poke32(GPU_MMIO_PHYS + GPU_INT_BASE + INT_RAWSTAT, 0);
  NTSTATUS st = RkgFlushCaches(Eng);
  KCHECK(st == STATUS_DEVICE_HARDWARE_ERROR && g_PgRec.Reset == 1u && g_PgRec.ResetEng == Eng &&
         g_PgRec.ResetReason == RKGPU_RESET_FLUSH_TIMEOUT,
    "RkgFlushCaches timeout: status 0x%08lx (want STATUS_DEVICE_HARDWARE_ERROR), PgHooks->ResetRequest called %lu time(s) "
    "(want 1) with engine %p (want %p) reason %lu (want %u = RKGPU_RESET_FLUSH_TIMEOUT)", st, g_PgRec.Reset,
    (VOID *)g_PgRec.ResetEng, (VOID *)Eng, g_PgRec.ResetReason, (ULONG)RKGPU_RESET_FLUSH_TIMEOUT);

  // 2. 分页命令表的写栅栏记录：RkgPagingExecute 经 FenceRecExec 交给执行端，来源 "paging command table"、来源对象 NULL、
  //    提交号 0，载荷就是记录头后面的附加数据
  union {
    RKG_PAGING_REC Rec;
    UCHAR          Bytes[sizeof(RKG_PAGING_REC) + 64u];
  } fr;
  RtlZeroMemory(&fr, sizeof fr);
  fr.Rec.Op = RKG_POP_SIGNAL_MONITORED_FENCE;
  fr.Rec.DataBytes = 32u;
  st = RkgPagingExecute(Dev, &fr.Rec);
  KCHECK(st == STATUS_SUCCESS && g_PgRec.Fence == 1u && g_PgRec.FenceDev == Dev && g_PgRec.FenceKind != NULL &&
         strcmp(g_PgRec.FenceKind, "paging command table") == 0 && g_PgRec.FenceSrc == NULL && g_PgRec.FenceId == 0ull &&
         g_PgRec.FencePayload == (const VOID *)fr.Rec.Pte && g_PgRec.FenceBytes == fr.Rec.DataBytes,
    "SIGNAL_MONITORED_FENCE record: status 0x%08lx, PgHooks->FenceRecExec called %lu time(s) (want 1), dev %p (want %p), "
    "kind '%s' (want 'paging command table'), src %p (want NULL), submit id %llu (want 0), payload %p (want Rec->Pte %p), "
    "bytes %lu (want %u)", st, g_PgRec.Fence, (VOID *)g_PgRec.FenceDev, (VOID *)Dev,
    g_PgRec.FenceKind != NULL ? g_PgRec.FenceKind : "(null)", g_PgRec.FenceSrc, g_PgRec.FenceId, g_PgRec.FencePayload,
    (const VOID *)fr.Rec.Pte, g_PgRec.FenceBytes, fr.Rec.DataBytes);

  // 3. NOTIFY_RESIDENCY：BuildPagingBuffer 经 AllocResidency 簿记，实参与 DDI 字段一致；记录表回 FALSE（外来分配），
  //    DDI 照样回 SUCCESS
  DXGKARG_BUILDPAGINGBUFFER a;
  RtlZeroMemory(&a, sizeof a);
  a.Operation = DXGK_OPERATION_NOTIFY_RESIDENCY;
  a.NotifyResidency.hAllocation = (HANDLE)(ULONG_PTR)0x7A10;
  a.NotifyResidency.Resident = 1;
  a.NotifyResidency.PhysicalAddress.SegmentId = 2;
  a.NotifyResidency.PhysicalAddress.SegmentOffset = 0x5000ull;
  st = RkgDxgkBuildPagingBuffer(Dev, &a);
  KCHECK(st == STATUS_SUCCESS && g_PgRec.Res == 1u && g_PgRec.ResDev == Dev && g_PgRec.ResAlloc == (HANDLE)(ULONG_PTR)0x7A10 &&
         g_PgRec.ResResident == TRUE && g_PgRec.ResSeg == 2u && g_PgRec.ResAddr == 0x5000ull,
    "NOTIFY_RESIDENCY: status 0x%08lx, PgHooks->AllocResidency called %lu time(s) (want 1), dev %p (want %p), alloc %p "
    "(want 0x7a10), resident %u (want 1), segment %lu (want 2), address 0x%llx (want 0x5000)", st, g_PgRec.Res,
    (VOID *)g_PgRec.ResDev, (VOID *)Dev, g_PgRec.ResAlloc, g_PgRec.ResResident, g_PgRec.ResSeg, g_PgRec.ResAddr);

  // 4. MAP_APERTURE_SEGMENT（真实的 vop_mmu 表，输入同第 2 节的开发板实测）：BuildPagingBuffer 经 Aperture 交给
  //    dispout_core.c 的应答，Args 就是传进来的那份、IsMap = 1；转调原表后这一段照常进表（map 行、换算出 MDL 第 0 页）
  uint32_t b = RkgVopMmuTableBuild(Eng, BOARD_FW_SCAN_PA, BOARD_FW_SCAN_LEN);
  PHYSICAL_ADDRESS lo, hi, skip;
  lo.QuadPart = 0;
  hi.QuadPart = (LONGLONG)((1ull << 32) - 1);
  skip.QuadPart = 0;
  PMDL mdl = MmAllocatePagesForMdlEx(lo, hi, skip, (SIZE_T)BOARD_AP_PAGES * PAGE_SIZE, MmWriteCombined, MM_ALLOCATE_FULLY_REQUIRED);
  RtlZeroMemory(&a, sizeof a);
  a.Operation = DXGK_OPERATION_MAP_APERTURE_SEGMENT;
  a.MapApertureSegment.SegmentId = RKG_VOPMMU_SEG_APERTURE;
  a.MapApertureSegment.OffsetInPages = (SIZE_T)((BOARD_AP_IOVA - 0x40000000ull) >> PAGE_SHIFT);
  a.MapApertureSegment.NumberOfPages = BOARD_AP_PAGES;
  a.MapApertureSegment.pMdl = mdl;
  ULONG mark = KmdLogMark();
  st = RkgDxgkBuildPagingBuffer(Dev, &a);
  ULONG64 pa0 = (mdl != NULL) ? ((ULONG64)MmGetMdlPfnArray(mdl)[0] << PAGE_SHIFT) : 0ull;
  KCHECK(b == RKG_VOPMMU_BUILD_OK && mdl != NULL && st == STATUS_SUCCESS && g_PgRec.Ap == 1u && g_PgRec.ApDev == (VOID *)Dev &&
         g_PgRec.ApArgs == (VOID *)&a && g_PgRec.ApIsMap == 1u && g_PgRec.ApSeq > 0 &&
         KmdLogFind(mark, "pg map_aperture #") != NULL,
    "MAP_APERTURE_SEGMENT (table build %u, mdl %p): status 0x%08lx, PgHooks->Aperture called %lu time(s) (want 1), dev %p "
    "(want %p), args %p (want %p), IsMap %u (want 1), op seq %ld (want > 0), 'pg map_aperture #' line logged %u", b,
    (VOID *)mdl, st, g_PgRec.Ap, g_PgRec.ApDev, (VOID *)Dev, g_PgRec.ApArgs, (VOID *)&a, g_PgRec.ApIsMap, (LONG)g_PgRec.ApSeq,
    KmdLogFind(mark, "pg map_aperture #") != NULL);

  // 5. 段 1 页表项的叶级 UPDATE（立即路径）：RkgPgPtePa 经 AperturePa 换算，叶表项写成光圈这一页背后的物理页（MDL 第 0
  //    页）；生成时的分配查询经 AllocQuery，写完的影子同步经 VidShadSync
  PRKG_PROCESS P = ProcCreate(Dev, (HANDLE)(ULONG_PTR)0x7A00);
  VM_PT t;
  PtAlloc(&t);
  const ULONG64 Va = 0x0000000000120000ull;
  ULONG idx = (ULONG)((Va >> PAGE_SHIFT) & 511u);
  DXGK_PTE pte;
  RtlZeroMemory(&pte, sizeof pte);
  pte.Valid = 1u;
  pte.Segment = RKG_SEG_APERTURE;
  pte.PageAddress = (BOARD_AP_IOVA - 0x40000000ull) >> PAGE_SHIFT;
  ULONG query0 = g_PgRec.Query;
  ULONG shad0 = g_PgRec.Shad;
  st = PgUpdateRepeat(Dev, P, &t, 0, Va, idx, 1, &pte);
  KCHECK(st == STATUS_SUCCESS && g_PgRec.ApPa >= 1u && g_PgRec.ApPaPage == pte.PageAddress && g_PgRec.ApPaRet == 1u &&
         pa0 != 0ull && (t.Va[idx] & MCUPT_PA_MASK) == pa0 && (t.Va[idx] & MCUPT_DESC_TYPE_MASK) == MCUPT_DESC_TABLE &&
         g_PgRec.Query == query0 + 1u && g_PgRec.Shad == shad0 + 1u,
    "segment-1 leaf update at va 0x%llx: status 0x%08lx, PgHooks->AperturePa called %lu time(s) (want >= 1) for page 0x%llx "
    "(want 0x%llx) returning %u (want 1), leaf entry %lu = 0x%llx (want pa 0x%llx, page descriptor), AllocQuery +%lu (want 1), "
    "VidShadSync +%lu (want 1)", Va, st, g_PgRec.ApPa, g_PgRec.ApPaPage, (ULONG64)pte.PageAddress, g_PgRec.ApPaRet, idx,
    t.Va[idx], pa0, g_PgRec.Query - query0, g_PgRec.Shad - shad0);

  // 6. PV 虚拟机进程（同第 15 节的登记）：工作者先销毁时按快照对来宾 VM 经 GroupsTerm 终止一次；来宾随后销毁时对自己的
  //    VM 再经 GroupsTerm 终止一次（这台 VM 没有组，转调原表是空操作）
  static const WCHAR GuestName[] = L"guest";
  PRKG_PROCESS Worker = ProcCreateEx(Dev, (HANDLE)(ULONG_PTR)0x7A01, FALSE, TRUE, TRUE, NULL, NULL, 0u);
  PRKG_PROCESS Guest = ProcCreateEx(Dev, (HANDLE)(ULONG_PTR)0x7A02, TRUE, FALSE, TRUE, (HANDLE)Worker, GuestName,
                                    RTL_NUMBER_OF(GuestName));
  RKG_VM *GuestVm = (Guest != NULL) ? Guest->Vm : NULL;
  ULONG term0 = g_PgRec.Term;
  RkgDxgkDestroyProcess(Dev, (HANDLE)Worker);
  ULONG termW = g_PgRec.Term - term0;
  BOOLEAN wOk = (g_PgRec.TermVm == GuestVm && GuestVm != NULL && g_PgRec.TermEng == Eng);
  RkgDxgkDestroyProcess(Dev, (HANDLE)Guest);
  ULONG termG = g_PgRec.Term - term0 - termW;
  KCHECK(termW == 1u && wOk && termG == 1u && g_PgRec.TermVm == GuestVm && g_PgRec.TermEng == Eng,
    "PV VM cleanup: worker destroy -> PgHooks->GroupsTerm %lu time(s) (want 1) for the guest VM (vm/engine match %u), guest "
    "destroy -> %lu more (want 1) for vm %p (want %p) engine %p (want %p)", termW, wOk, termG, (VOID *)g_PgRec.TermVm,
    (VOID *)GuestVm, (VOID *)g_PgRec.TermEng, (VOID *)Eng);

  Dev->PgHooks = g_PgRec.Orig;
  RkgDxgkDestroyProcess(Dev, (HANDLE)P);
  PtFree(&t);
  RkgVopMmuTableTearDown(Eng);
  if (mdl != NULL) {
    MmFreePagesFromMdl(mdl);
    ExFreePool(mdl);
  }
  GpuWinDrop(Dev);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

int main(int argc, char **argv)
{
  if (!KmdInit(argc, argv)) return 2;
  TestResvLinkOtherL2();
  TestVopMmuTeardownReaders();
  TestVopMmuTeardownWaitsReader();
  TestPgHooksTable();                 // 第 17 节；排在前面：pg-hooks-route 要建 vop_mmu 表，后面的用例会故意留表（漏表计数）
  TestPgHooksRoute();
  TestBstorViewVsDestroy();
  TestStdAllocPrivSize();
  TestMcuReadWaitsMcuWin();
  TestBstorWriteLocksPages();
  TestHeapChainBoard();
  TestHeapCtxShare();
  TestHeapPfAllChunks();                              // Parameters\PfHeapAll：超过 16 块的堆行与块的头尾
  TestQueuedUpdatePtLive();
  TestQueuedUpdatePtReleased();
  TestQueuedUpdateProcessDestroyed();
  TestQueuedCopyPtReleased();
  TestQueuedUpdatePtHeldUntilUnlock();
  TestQueuedDropRecords();
  TestQueuedUpdateDuplicate();
  TestQueuedUpdateMultipass();
  TestQueuedCopyMultipass();
  TestQueuedUpdateProcessTeardown();
  TestQueuedLockDrainAtRemove();
  TestQueuedEndAbandonedBuffer();
  TestQueuedEndModes();
  TestCohFlushCountsOnly();
  TestCohFlushFlushesOwn();
  TestFenceMapRefuses();
  TestMemVmFlushCaches();
  TestMemVmSetRoot();
  TestMemVmReleaseAllAs();
  TestPgVaPaAndRecordClose();
  TestPgResvLinkedCount();
  TestPgProcessVmAttr();
  TestPgProcessFromHandle();
  TestPgFenceUnmapAndGpuRead();
  TestAllocAcctAndQuery();
  TestVopMmuShellState();
  TestPgOwnPtBufferPvVm();
  TestVmKernelMap();
  TestVmAsSuspendResume();
  TestVidShadTable();
  TestVidShadHoldHandOver();
  TestVidShadPurgeBeforeRelease();
  TestMmuAs0Lifecycle();
  TestVopMmuIrqAndDrain();
  TestKlogSysRunSampled();            // 必须排在最后：它执行 2049 次分页命令表，会改掉之后用例那次执行的限频累计数
  return KmdFinish("test_kmd_mem");
}
