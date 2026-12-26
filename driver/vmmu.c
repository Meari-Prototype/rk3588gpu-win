// vmmu.c：视频单元的影子页表（VID-MMU-SHAD）——建、同步、清空与释放。视频单元经自己的 IOMMU 访问内存，
//   看到的是本驱动写进它页目录的地址；这张目录是进程 GPU 页表的影子，只覆盖 4 GiB 以下、预留区之外、0xFFE00000
//   以下的映射。形状、首次填充、叶级与上级同步、可见性、释放与并发规则见 docs\video\iommu\shadow-tables\design.md，
//   接口与日志行见同目录 reference.md；纯逻辑（范围判定、槽号、同步计划、走表写影子）在 video_calc.h，本文件提供
//   三个回调（表页缓存、按物理地址读 GPU 页表）、进程对象上的建与释放，以及分页执行路径的钩子入口。
//   一个进程最多两份影子：vdec0 的第 2 版与 AV1 的 VSI。两者的两级下标与范围条件相同，只有表项与目录项的编码
//   不同（见 video_vsi_calc.h）；VSI 的三种表页（PTA 页、目录与页表页）都必须在 4 GiB 以下，走 gem.c 的
//   4 GiB 以下取页入口。
//   第 2 版的影子另按开关 VideoSramRcb 把两个解码核的 SRAM 行缓冲窗口（0xFFF00000 与 0xFFE00000，见
//   video_rcb_calc.h）写进同一张目录的最上面 2 MiB；作业启动时按固定表把行缓冲地址换成窗口内的地址（vdec.c）。
//   IOMMU 的寄存器、打开与关闭分页不在这里（由 video_hw.c 与 video_rtpm.c 的入口负责）。
// 文档：VID-MMU-SHAD
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "rk3588gpu.h"
#include "video.h"
#include "video_rcb_calc.h" // SRAM 行缓冲的两个窗口与按页写入影子的计算（video_calc.h 的影子页表）
#include "render.h"     // RKG_PROCESS / RKG_VM、RkgEng、表页缓存的分配与释放
#include "wddmif.h"     // RKG_POP_*、GpuLog、GpuBarrier
#include "vidshadhold.h" // 扣留链的纯逻辑（Dev->Vid->VidShadHeldList 的项；主机单测同一份）
#include "vmmu.h"       // RkgVidShadHook / RkgVidShadRelease 的原型（唯一一份；定义方 vmmu.c、登记方 device.c（RKG_PG_HOOKS.VidShadSync）、
                        //   ddi.c 与主机单测同样包含；paging.c 经表调钩子）

C_ASSERT(RKG_VID_HELD_ENG_ALL == RKG_VID_SHAD_ENG_ALL);
C_ASSERT(RKG_VID_ENGINE_VDEC0 == 0 && RKG_VID_ENGINE_AV1 == 1);

// video_calc.h 的两条描述符掩码是 GPU 页表格式（LPAE）的副本：本文件不引它，用这里的核对钉住两边相同
C_ASSERT(RKG_VID_SHAD_DESC_TYPE == MCUPT_DESC_TABLE);
C_ASSERT(RKG_VID_SHAD_DESC_PA == MCUPT_PA_MASK);
C_ASSERT(RKG_VID_SHAD_PAGE == MCUPT_PAGE_SIZE);
C_ASSERT(RKG_VID_SHAD_GPU_ENTRIES == MCUPT_ENTRIES);

#define RKG_VID_SHAD_MAGIC      0x53475652u   // 'R','V','G','S'：影子页表对象（两个字段都指向它）
// 限频口径与分页执行路径相同（paging.c 的 RKG_PG_LOG_FIRST）：前这么多次用 W（或 I），之后降为 D。32 位进程的
//   叶级写入不出 4 GiB，64 位进程的叶级写入常常整段落在 4 GiB 以上，截断行会逐条出现。
#define RKG_VID_SHAD_LOG_FIRST  32u

// 影子页表对象的驱动侧外壳（纯逻辑部分在 video_calc.h 的 RKG_VID_SHAD）。三个回调的上下文就是本结构：
//   Ram 是本次走表用的物理内存表——MmGetPhysicalMemoryRanges 要分配一块内存，按物理地址读表之前先核对地址落在
//   其中，读 MMIO 会外部中止；一次走表只取一次，走出钩子就释放。
//   Pta 与 PtaPa 只有 VSI 的影子有：PtaPa 是 PTA 页的物理地址，作业写进 0x38C；PTA[0] 指向目录 S.Dir。
//   第 2 版的影子没有 PTA。
typedef struct _RKG_VID_SHAD_VM {
  ULONG                   Magic;         // RKG_VID_SHAD_MAGIC
  RKG_VID_SHAD            S;             // 影子页表本体（目录、页表页、走表缓冲、回调、表格式）
  PGPU_DEVICE             Dev;
  PRKG_PROCESS            P;
  PPHYSICAL_MEMORY_RANGE  Ram;           // 走表期间的物理内存表；不在钩子里时为 NULL
  volatile uint32_t      *Pta;           // VSI 的 PTA 页（1024 项，只用第 0 项）；第 2 版的影子为 NULL
  ULONG64                 PtaPa;         // PTA 页物理地址，作业写进 0x38C；PTA[0] 指向目录（VSI 的影子才有）
  ULONG                   SramMapped;    // 1 = 两个 SRAM 行缓冲窗口都已完整写进这份影子；只有第 2 版的影子会置。
                                         //   0 = 这份影子没有映射窗口（开关为 0 时建立，或窗口映射失败）：
                                         //   本进程的作业不替换行缓冲地址
  ULONG                   LogMismatch;   // 首项地址与起始下标不一致的原因行已写过（之后只计数）
  ULONG                   LogReadFail;   // 读表失败的原因行已写过
  ULONG                   LogPageFail;   // 页表页分配失败的原因行已写过
  ULONG                   LogPageHigh;   // 页表页 ≥ 4 GiB、编不进 VSI 目录项的原因行已写过
  struct _RKG_VID_SHAD_VM *AllNext;      // Dev->Vid->VidShadAll 链（PagingLock）：本设备挂在进程上的全部影子
} RKG_VID_SHAD_VM;

// 设备级链 Dev->Vid->VidShadAll 的挂与摘（持 PagingLock）。发布时挂上；还页或交给扣留项时摘下（之后进程的页表更新
//   不再同步它）。不带进程的 COPY 记录按这条链对全部进程清空影子。
static VOID
RkgVidShadAllLink (_Inout_ RKG_VID_SHAD_VM *X)
{
  X->AllNext = (RKG_VID_SHAD_VM *)X->Dev->Vid->VidShadAll;
  X->Dev->Vid->VidShadAll = X;
}

static VOID
RkgVidShadAllUnlink (_Inout_ RKG_VID_SHAD_VM *X)
{
  RKG_VID_SHAD_VM **Pp = (RKG_VID_SHAD_VM **)&X->Dev->Vid->VidShadAll;

  while (*Pp != NULL) {
    if (*Pp == X) {
      *Pp = X->AllNext;
      break;
    }
    Pp = &(*Pp)->AllNext;
  }
  X->AllNext = NULL;
}


// 日志行里指向这一份影子的词：第 2 版的行文与只有第 2 版时逐字相同（"vdec: shadow table ..."），VSI 的
//   行文加 "av1" 以便两份并存时读得出来是哪一份（"vdec: av1 shadow table ..."）。
static const char *
RkgVidShadWord (const RKG_VID_SHAD_VM *X)
{
  return (X->S.Fmt == RKG_VID_SHAD_FMT_VSI) ? "av1 shadow" : "shadow";
}

// [Pa, Pa + Bytes) 是否整段落在 Windows 管的物理内存里（MmGetPhysicalMemoryRanges 的表，以全 0 项结尾）。
//   与只读走表查询的判定相同：不在就不读，避免读 MMIO 或固件保留区时外部中止。
static BOOLEAN
RkgVidShadPaIsRam (_In_ const PHYSICAL_MEMORY_RANGE *Ram, _In_ ULONG64 Pa, _In_ ULONG64 Bytes)
{
  for (; Ram->BaseAddress.QuadPart != 0 || Ram->NumberOfBytes.QuadPart != 0; Ram++) {
    ULONG64 Base = (ULONG64)Ram->BaseAddress.QuadPart;
    ULONG64 Len = (ULONG64)Ram->NumberOfBytes.QuadPart;

    if (Pa >= Base && Pa - Base < Len && Bytes <= Len - (Pa - Base)) {
      return TRUE;
    }
  }
  return FALSE;
}

// 从表页缓存取一张表页（4 KiB，交出时已清零）。1 = 成功；失败时把返回码写进 *Status，日志要写出原因。
//   Below4G 为真时走 gem.c 的 4 GiB 以下入口（VSI 的 PTA 页、目录与页表页）；第 2 版的影子可以落在任何位置。
static uint32_t
RkgVidShadPageGet (_In_ RKG_VID_SHAD_VM *X, _In_ BOOLEAN Below4G, _Out_ volatile uint32_t **Cpu,
                   _Out_ ULONG64 *Pa, _Out_ int32_t *Status)
{
  PVOID    C = NULL;
  ULONG64  P = 0ull;
  NTSTATUS St;

  *Cpu = NULL;
  *Pa = 0ull;
  St = (Below4G != FALSE) ? RkgTablePageAllocBelow4G(RkgEng(X->Dev), &C, &P)
                          : RkgTablePageAlloc(RkgEng(X->Dev), &C, &P);
  if (!NT_SUCCESS(St) || C == NULL) {
    if (Status != NULL) {
      *Status = (int32_t)St;
    }
    return 0u;
  }
  *Cpu = (volatile uint32_t *)C;
  *Pa = (ULONG64)P;
  return 1u;
}

// 回调：分配一张影子表页。VSI 的影子走 4 GiB 以下的入口，第 2 版的走表页缓存（与 V2 的既有行为相同）。
static uint32_t
RkgVidShadAlloc (void *Ctx, volatile uint32_t **Cpu, uint64_t *Pa, int32_t *Status)
{
  RKG_VID_SHAD_VM *X = (RKG_VID_SHAD_VM *)Ctx;

  return RkgVidShadPageGet(X, (X->S.Fmt == RKG_VID_SHAD_FMT_VSI) ? TRUE : FALSE, Cpu, Pa, Status);
}

// 回调：还一张影子表页。
static void
RkgVidShadFree (void *Ctx, volatile uint32_t *Cpu, uint64_t Pa)
{
  RKG_VID_SHAD_VM *X = (RKG_VID_SHAD_VM *)Ctx;

  RkgTablePageFree(RkgEng(X->Dev), (PVOID)Cpu, (ULONG64)Pa);
}

// 回调：按物理地址读一张 GPU 页表（4 KiB、512 个 8 字节描述符）。1 = 读到整张表。
//   只读整张已对齐的表页：地址必须 4 KiB 对齐、小于 2^40、整段在物理内存表里。MmCopyMemory 要求 PASSIVE，
//   分页记录的执行满足（RkgPagingExecute 的约定）。
static uint32_t
RkgVidShadRead (void *Ctx, uint64_t Pa, void *Buf)
{
  RKG_VID_SHAD_VM *X = (RKG_VID_SHAD_VM *)Ctx;
  MM_COPY_ADDRESS  Src;
  SIZE_T           Got = 0;
  NTSTATUS         St;

  if (Buf == NULL || X->Ram == NULL) {
    return 0u;
  }
  if ((Pa & (MCUPT_PAGE_SIZE - 1ull)) != 0ull || Pa >= MCUPT_OA_LIMIT ||
      !RkgVidShadPaIsRam(X->Ram, (ULONG64)Pa, (ULONG64)MCUPT_PAGE_SIZE)) {
    return 0u;
  }
  RtlZeroMemory(&Src, sizeof(Src));
  Src.PhysicalAddress.QuadPart = (LONGLONG)Pa;
  St = MmCopyMemory(Buf, Src, (SIZE_T)MCUPT_PAGE_SIZE, MM_COPY_MEMORY_PHYSICAL, &Got);
  if (!NT_SUCCESS(St) || Got != (SIZE_T)MCUPT_PAGE_SIZE) {
    return 0u;
  }
  return 1u;
}

// 对象指针 → 影子页表外壳；没有建过或 magic 不对 → NULL
static RKG_VID_SHAD_VM *
RkgVidShadObj (_In_opt_ PVOID Obj)
{
  RKG_VID_SHAD_VM *X;

  if (Obj == NULL) {
    return NULL;
  }
  X = (RKG_VID_SHAD_VM *)Obj;
  return (X->Magic == RKG_VID_SHAD_MAGIC) ? X : NULL;
}

// 进程的第 2 版影子（扣留与旧路径只用这一份）
static RKG_VID_SHAD_VM *
RkgVidShadGet (_In_opt_ PRKG_PROCESS P)
{
  return RkgVidShadObj((P != NULL) ? P->VidShad : NULL);
}

// 进程的 VSI 影子
static RKG_VID_SHAD_VM *
RkgVidShadGetVsi (_In_opt_ PRKG_PROCESS P)
{
  return RkgVidShadObj((P != NULL) ? P->VidShadVsi : NULL);
}

// 影子页表的根：SetRootPageTable 给的根表物理地址（根级 UPDATE 的观察值在没有 DDI 值时也落到 Vm->RootPa），
//   没有时取 RKG_PROCESS.RootPaSeen。两个来源都没有 → 0（系统进程与从未见过根表写入的进程，首次填充跳过）。
static ULONG64
RkgVidShadRoot (_In_ const RKG_PROCESS *P)
{
  if (P->Vm != NULL && P->Vm->RootPa != 0ull) {
    return P->Vm->RootPa;
  }
  return (ULONG64)P->RootPaSeen;
}

// 页表页 ≥ 4 GiB、编不进 VSI 目录项时的原因行：写出页表页的
//   物理地址、正在写的 GPU VA、级与累计次数。同一份影子只写第一次，之后只累加计数。
static void
RkgVidShadLogPageHigh (_In_ RKG_VID_SHAD_VM *X, _In_ ULONG Level, _In_ const RKG_VID_SHAD_RES *Res)
{
  if (Res->PageHigh == 0u) {
    return;
  }
  X->Dev->Vid->ShadPageHigh += Res->PageHigh;
  if (X->LogPageHigh == 0u) {
    X->LogPageHigh = 1u;
    GpuLog('E', "vdec: %s table of process %p (pid %p): page table page pa %llx needed for gpu va %llx (level %u) is "
           "at or above 4 GiB and cannot be encoded in a VSI directory entry; that page is not written (n=%u, dir %llx)",
           RkgVidShadWord(X), X->P, X->P->Pid, Res->PageHighPa, Res->PageHighVa, Level, X->Dev->Vid->ShadPageHigh,
           X->S.DirPa);
  }
}

// 建一份影子页表：一张目录（4 KiB）+ 按需的页表页，再从根表起填充 4 GiB 以下、预留区之外的映射。
//   Set 为 RKG_VID_SHAD_SET_V2 或 RKG_VID_SHAD_SET_VSI：VSI 另建一张 PTA 页（第 0 项指向目录），三种表页都走
//   4 GiB 以下的取页入口，表格式为 VSI。调用者与时机：第 2 版由节点 1 的第一个视频上下文建立时调用（编码节点与
//   vdec0 共用这一份），VSI 由节点 2 的第一个视频上下文建立时调用（PASSIVE，持 CtlLock），此后该进程的分页记录按对应的字段同步。
//   这一份已经建过时什么都不做。根表物理地址两个来源都没有时照样建目录、写一行 W：此后由叶级同步逐步补齐。
//   取根表、填充与发布（写进程对象的两个字段）三步在 Dev->PagingLock 内做完：该进程的页表更新由系统的分页上下文
//   提交、在 PagingLock 下执行，不经这个新上下文；不持锁时，填充读过某张叶表、发布之前到达的叶级 UPDATE 看到
//   字段为 NULL 就跳过，影子缺项或留着旧项。持锁之后这条 UPDATE 要么在填充之前执行（填充读到新值），要么在发布
//   之后执行（钩子同步它）。锁序 CtlLock → PagingLock。
_IRQL_requires_(PASSIVE_LEVEL)
static NTSTATUS
RkgVidShadCreateOne (_In_ PGPU_DEVICE Dev, _Inout_ PRKG_PROCESS P, _In_ uint32_t Set)
{
  RKG_VID_SHAD_VM       *X;
  RKG_VID_SHAD_OPS       Ops;
  RKG_VID_SHAD_RES       Res;
  RKG_VID_SHAD_RES       RcbRes;
  PPHYSICAL_MEMORY_RANGE Ram;
  volatile uint32_t     *Dir = NULL;
  uint64_t               DirPa = 0ull;
  volatile uint32_t     *Pta = NULL;
  uint64_t               PtaPa = 0ull;
  uint32_t               PtaEnt = 0u;
  uint32_t               RcbPages = 0u;
  uint32_t               RcbWant = 0u;
  ULONG64                Root;
  int32_t                St = 0;
  BOOLEAN                Vsi = (Set == RKG_VID_SHAD_SET_VSI) ? TRUE : FALSE;
  BOOLEAN                RcbTry = FALSE;

  if (Dev == NULL || P == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  if ((Vsi != FALSE) ? (P->VidShadVsi != NULL) : (P->VidShad != NULL)) {
    return STATUS_SUCCESS;
  }
  X = (RKG_VID_SHAD_VM *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*X), RKG_POOL_TAG);
  if (X == NULL) {
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  RtlZeroMemory(X, sizeof(*X));
  X->Magic = RKG_VID_SHAD_MAGIC;
  X->Dev = Dev;
  X->P = P;
  if (RkgVidShadPageGet(X, Vsi, &Dir, &DirPa, &St) == 0u) {
    ExFreePoolWithTag(X, RKG_POOL_TAG);
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  if (Vsi != FALSE) {
    if (RkgVidShadPageGet(X, TRUE, &Pta, &PtaPa, &St) == 0u) {
      RkgTablePageFree(RkgEng(Dev), (PVOID)Dir, DirPa);
      ExFreePoolWithTag(X, RKG_POOL_TAG);
      return STATUS_INSUFFICIENT_RESOURCES;
    }
    if (RkgVidVsiPta(DirPa, &PtaEnt) == 0u) {
      /* 目录 ≥ 4 GiB：PTA[0] 只存 32 位，编不出。分配入口已经限了 4 GiB 以下，这一条是防御 */
      RkgTablePageFree(RkgEng(Dev), (PVOID)Pta, PtaPa);
      RkgTablePageFree(RkgEng(Dev), (PVOID)Dir, DirPa);
      ExFreePoolWithTag(X, RKG_POOL_TAG);
      return STATUS_INSUFFICIENT_RESOURCES;
    }
    Pta[0] = PtaEnt;                                 // 对齐的 32 位 volatile 写（表页是写合并映射）
    X->Pta = Pta;
    X->PtaPa = (ULONG64)PtaPa;
  }
  Ops.Ctx = X;
  Ops.PageAlloc = RkgVidShadAlloc;
  Ops.PageFree = RkgVidShadFree;
  Ops.TableRead = RkgVidShadRead;
  RkgVidShadInit(&X->S, Dir, DirPa, &Ops);
  if (Vsi != FALSE) {
    X->S.Fmt = RKG_VID_SHAD_FMT_VSI;                 // 页表页的取页回调据此走 4 GiB 以下入口
  }
  RtlZeroMemory(&Res, sizeof(Res));
  RtlZeroMemory(&RcbRes, sizeof(RcbRes));
  RkgLockAcquire(&Dev->PagingLock);
  Root = RkgVidShadRoot(P);
  Ram = MmGetPhysicalMemoryRanges();
  X->Ram = Ram;
  (VOID)RkgVidShadFill(&X->S, Root, (uint64_t)P->ResvStart, (uint64_t)P->ResvSize, &Res);
  // SRAM 行缓冲的两个窗口：只在建第 2 版的影子、开关 VideoSramRcb 为 1 时映射。位置在首次填充之后、GpuBarrier 与
  //   发布之前、PagingLock 之内：窗口的页表项此后不再变（同步与清除都不碰这一段），发布出去的目录一次就是完整的。
  //   页表页可能已被同步建好，也可能由这里第一次建立（RkgVidShadPut 按需分配）。两个窗口要都写完才置 SramMapped：
  //   部分映射时作业可能换到缺页的地址，提交时只看这一位
  if (Vsi == FALSE && Dev->Vid->RcbOn != 0u) {
    RcbTry = TRUE;
    RcbWant = (uint32_t)((RkgVidRcbWinVdec0.Size + RkgVidRcbWinVdec1.Size) >> RKG_VID_SHAD_PAGE_SHIFT);
    RcbPages = RkgVidRcbShadMap(&X->S, &RkgVidRcbWinVdec0, &RcbRes);
    if (RcbPages != 0u) {
      RcbPages += RkgVidRcbShadMap(&X->S, &RkgVidRcbWinVdec1, &RcbRes);
    }
    if (RcbPages == RcbWant) {
      X->SramMapped = 1ul;
    }
  }
  X->Ram = NULL;
  if (Ram != NULL) {
    ExFreePool(Ram);
  }
  GpuBarrier();                                      // dsb sy：目录与页表页先于写进 DTE_ADDR（VSI 是写进 PTA[0]）可见
  if (Vsi != FALSE) {
    P->VidShadVsi = X;
    P->VidShadVsiPta = (ULONG64)PtaPa;
  } else {
    P->VidShad = X;
    P->VidShadPa = (ULONG64)DirPa;
  }
  RkgVidShadAllLink(X);
  RkgLockRelease(&Dev->PagingLock);
  Dev->Vid->ShadCreate++;
  Dev->Vid->ShadWalk += Res.Walked;
  Dev->Vid->ShadSync += Res.Pages + Res.Cleared;
  if (Res.NoRoot != 0u) {
    Dev->Vid->ShadNoRoot++;
    GpuLog('W', "vdec: %s table for pid %p (process %p): root page table unknown (no SetRootPageTable and no lvl-3 "
           "UPDATE seen yet), first fill skipped (dir %llx); later page table updates fill it (n=%u)", RkgVidShadWord(X),
           P->Pid, P, DirPa, Dev->Vid->ShadNoRoot);
  } else if (Vsi != FALSE) {
    GpuLog('I', "vdec: av1 shadow table for pid %p: pta %llx, dir %llx, %u page tables, %u pages filled (%u pages walked, "
           "%u read failures)", P->Pid, P->VidShadVsiPta, DirPa, X->S.PtCount, Res.Pages, Res.Walked, Res.ReadFail);
  } else {
    GpuLog('I', "vdec: shadow table for pid %p: dir %llx, %u page tables, %u pages filled (%u pages walked, %u read "
           "failures)", P->Pid, P->VidShadPa, X->S.PtCount, Res.Pages, Res.Walked, Res.ReadFail);
  }
  // SRAM 行缓冲的窗口映射行紧跟在这一份影子的行之后：成功写一行 I（两个窗口的 IOVA、物理地址与页数），
  //   失败写一行 W（窗口、IOVA、写完的页数与分配失败的地址、返回码），并把本进程的作业不替换的事写在这一行里
  if (RcbTry != FALSE) {
    if (X->SramMapped != 0ul) {
      GpuLog('I', "vdec: shadow table for pid %p (process %p): SRAM row buffer windows mapped: %s iova %llx -> pa %llx "
             "(%u pages), %s iova %llx -> pa %llx (%u pages) (dir %llx)", P->Pid, P, RkgVidRcbWinVdec0.Name,
             RkgVidRcbWinVdec0.Iova, RkgVidRcbWinVdec0.Pa,
             (ULONG)(RkgVidRcbWinVdec0.Size >> RKG_VID_SHAD_PAGE_SHIFT), RkgVidRcbWinVdec1.Name,
             RkgVidRcbWinVdec1.Iova, RkgVidRcbWinVdec1.Pa,
             (ULONG)(RkgVidRcbWinVdec1.Size >> RKG_VID_SHAD_PAGE_SHIFT), DirPa);
    } else {
      Dev->Vid->RcbMapFail++;
      GpuLog('W', "vdec: shadow table for pid %p (process %p): SRAM row buffer windows (%s iova %llx -> pa %llx, %s iova "
             "%llx -> pa %llx) could not all be mapped: %u of %u pages written, page table allocation failed at gpu va "
             "%llx, status 0x%08x; the jobs of this process do not use the SRAM row buffer (n=%u, dir %llx)", P->Pid, P,
             RkgVidRcbWinVdec0.Name, RkgVidRcbWinVdec0.Iova, RkgVidRcbWinVdec0.Pa, RkgVidRcbWinVdec1.Name,
             RkgVidRcbWinVdec1.Iova, RkgVidRcbWinVdec1.Pa, RcbPages, RcbWant, RcbRes.PageFailVa,
             (ULONG)RcbRes.PageFailSt, Dev->Vid->RcbMapFail, DirPa);
    }
  }
  if (Res.ReadFail != 0u) {
    Dev->Vid->ShadReadFail += Res.ReadFail;
    if (X->LogReadFail == 0u) {
      X->LogReadFail = 1u;
      GpuLog('E', "vdec: %s table for pid %p: reading GPU page table pa %llx failed while filling; that range is "
             "treated as unmapped (n=%u, dir %llx)", RkgVidShadWord(X), P->Pid, Res.ReadFailPa, Dev->Vid->ShadReadFail,
             DirPa);
    }
  }
  if (Res.PageFail != 0u) {
    Dev->Vid->ShadPageFail += Res.PageFail;
    if (X->LogPageFail == 0u) {
      X->LogPageFail = 1u;
      GpuLog('E', "vdec: %s table for pid %p: page table allocation failed at va %llx, status 0x%08x while filling; "
             "that page is not written (n=%u, dir %llx)", RkgVidShadWord(X), P->Pid, Res.PageFailVa,
             (ULONG)Res.PageFailSt, Dev->Vid->ShadPageFail, DirPa);
    }
  }
  RkgVidShadLogPageHigh(X, 0ul, &Res);
  return STATUS_SUCCESS;
}

// 建第 2 版的影子页表（节点 1 的第一个视频上下文）。调用点在 ddi.c，原型写在那里。
_Use_decl_annotations_
NTSTATUS
RkgVidShadCreate (_In_ PGPU_DEVICE Dev, _Inout_ PRKG_PROCESS P)
{
  return RkgVidShadCreateOne(Dev, P, RKG_VID_SHAD_SET_V2);
}

// 建 VSI 的影子页表（节点 2 的第一个视频上下文）。调用点归节点与上下文那一步（ddi.c），原型在 video.h。
_Use_decl_annotations_
NTSTATUS
RkgVidShadCreateVsi (_In_ PGPU_DEVICE Dev, _Inout_ PRKG_PROCESS P)
{
  return RkgVidShadCreateOne(Dev, P, RKG_VID_SHAD_SET_VSI);
}

// 本进程第 2 版影子是否映射了 SRAM 行缓冲的两个窗口（1 = 已完整映射，0 = 没有影子或没有窗口）。提交作业时用它决定
//   要不要置"行缓冲地址替换"的作业标志：影子建在开关打开之前或映射失败时，本进程的作业不替换。任意 IRQL：只读外壳
//   上的一个字，进程对象由调用者保证在这一刻有效（提交路径持上下文引用）。
_Use_decl_annotations_
uint32_t
RkgVidShadSramMapped (_In_opt_ PRKG_PROCESS P)
{
  RKG_VID_SHAD_VM *X = RkgVidShadGet(P);

  return (X != NULL) ? X->SramMapped : 0ul;
}

// 写表里第一个"标了地址、影子里却没有映射"的条目（判定见 video_calc.h 的 RkgVidShadUnmapped）：1 = 找到并填好出参，
//   0 = 全部有映射或没有地址条目（进程没有这一份影子时也返回 0：那一档由"没有影子目录"的判定先拦下）。
_Use_decl_annotations_
uint32_t
RkgVidShadUnmappedOf (_In_opt_ PRKG_PROCESS P, _In_ uint32_t HeldFmt, _In_ uint32_t Unit, _In_ const RKG_VID_SUB_PRIV *Priv,
                      _In_ const RKG_VID_REG_ENTRY *Entry, _In_ uint32_t MaxEntries, _Out_opt_ uint32_t *Idx,
                      _Out_opt_ uint32_t *Reg, _Out_opt_ uint32_t *Va)
{
  RKG_VID_SHAD_VM *X = (HeldFmt == RKG_VID_HELD_FMT_VSI) ? RkgVidShadGetVsi(P) : RkgVidShadGet(P);

  // 出参先清零：返回 0（全部有映射或没有影子）时也有确定的值。
  if (Idx != NULL) {
    *Idx = 0u;
  }
  if (Reg != NULL) {
    *Reg = 0u;
  }
  if (Va != NULL) {
    *Va = 0u;
  }
  return (X != NULL) ? RkgVidShadUnmapped(&X->S, Unit, Priv, Entry, MaxEntries, Idx, Reg, Va) : 0ul;
}

// =====================================================================================================================
// 清项之后按 IOVA 清视频 IOMMU 的 TLB（video_calc.h 的 RKG_VID_SHAD_ZAP_*）：影子清掉一项时，正在用这份影子执行
//   作业的单元可能还缓存着那一页的旧映射，而系统随后可以复用这些物理页。同步引擎每清一项就经 RKG_VID_SHAD.Zap 通知
//   这里，这里攒批、逐引擎判定并写寄存器：
//   - 每批最多 RKG_VID_SHAD_ZAP_MAX 个 IOVA：满一批就在每台引擎的 VidJobLock 内清这一批，下一批重新取锁、重新判定
//     （判定要读队首作业与"在运行"，两次之间可能已经换了作业）。
//   - 锁内只做判定与寄存器写：不写日志、不分配、不取别的锁。锁序沿用分页路径的 PagingLock（调用者已持）→ VidJobLock。
//   - 清 TLB 之前先做一次 dsb：表页是写合并映射，写在屏障之前对 IOMMU 不可见，此时清 TLB 只会让单元按旧表项再填一次。
//   - 第 2 版的影子由 vdec0、两个编码核、vdec1、VDPU121、rkjpegd、四个 JPEG 编码核、两个 RGA3 核与 IEP2 共用，
//     每个用它执行作业的引擎都要清；AV1 的 VSI IOMMU 没有按 IOVA 的寄存器，整表刷一次。
// 各单元的组基址取它的 Bank（与打开、关闭分页与切换页目录同一份），组窗口由 RkgVidSeqWin 按寄存器组取。
typedef struct _RKG_VID_SHAD_ZAP_ENG {
  uint32_t                Eng;    // 引擎号（GPU_VIDEO.Eng[] 的下标）
  uint32_t                Space;  // 组窗口所在的寄存器组（RKG_VID_SP_*）
  uint32_t                Core;   // 编码核：0 或 1；别的寄存器组不看它
  const RKG_VID_MMU_BANK *Bank;   // 组基址与组数
} RKG_VID_SHAD_ZAP_ENG;

static const RKG_VID_SHAD_ZAP_ENG vidShadZapEng[] = {
  { RKG_VID_ENGINE_VDEC0,   RKG_VID_SP_VDEC0,    0u, &RkgVidMmuBankVdec0 },
  { RKG_VID_ENGINE_VENC0,   RKG_VID_SP_VENC_MMU, 0u, &RkgVidVencMmuBank },
  { RKG_VID_ENGINE_VDEC1,   RKG_VID_SP_VDEC1,    0u, &RkgVidMmuBankVdec0 },  // vdec1 的组基址与 vdec0 相同（+0x700、+0x740）
  { RKG_VID_ENGINE_VENC1,   RKG_VID_SP_VENC_MMU, 1u, &RkgVidVencMmuBank },
  { RKG_VID_ENGINE_VDPU121, RKG_VID_SP_VDPU121,  0u, &RkgVidMmuBankV121 },
  { RKG_VID_ENGINE_JPEGD,   RKG_VID_SP_JPEGD,    0u, &RkgVidMmuBankJpgd },
  { RKG_VID_ENGINE_JPEGE0,  RKG_VID_SP_JPEGE0,   0u, &RkgVidMmuBankJpe0 },
  { RKG_VID_ENGINE_JPEGE1,  RKG_VID_SP_JPEGE1,   0u, &RkgVidMmuBankJpe1 },
  { RKG_VID_ENGINE_JPEGE2,  RKG_VID_SP_JPEGE2,   0u, &RkgVidMmuBankJpe2 },
  { RKG_VID_ENGINE_JPEGE3,  RKG_VID_SP_JPEGE3,   0u, &RkgVidMmuBankJpe3 },
  { RKG_VID_ENGINE_RGA3_0,  RKG_VID_SP_RGA3_0,   0u, &RkgVidMmuBankRga30 },
  { RKG_VID_ENGINE_RGA3_1,  RKG_VID_SP_RGA3_1,   0u, &RkgVidMmuBankRga31 },
  { RKG_VID_ENGINE_IEP2,    RKG_VID_SP_IEP2,     0u, &RkgVidMmuBankIep2 },
};

#define RKG_VID_SHAD_ZAP_ENGINES  (sizeof(vidShadZapEng) / sizeof(vidShadZapEng[0]))

// 一条分页记录清项期间攒起来的东西与累计结果：结果在同步结束之后写进 GPU_VIDEO（ShadZap*）并写一行汇总
typedef struct _RKG_VID_SHAD_ZAP_CTX {
  RKG_VID_SHAD_VM        *X;                              // 这份影子（Key 取它的目录或 PTA 页物理地址）
  RKG_VID_SHAD_ZAP_RUN    Run;                            // 第 2 版的攒批；VSI 不攒（整表刷一次）
  ULONG                   Vsi;                            // 1 = 这份影子是 VSI 格式
  ULONG                   Iovas;                          // 通知过来的 IOVA 个数
  ULONG                   Cleared;                        // 清过 TLB 的 IOVA 个数（至少在一台引擎上清过）
  ULONG                   Lines;                          // 写进寄存器的笔数
  ULONG                   Batches;                        // 清过的批数
  ULONG                   Engines;                        // 判定为 ZAP 的引擎次数
  ULONG                   Pick[RKG_VID_SHAD_ZAP_TOTAL];   // 五种判定结果各几次
} RKG_VID_SHAD_ZAP_CTX;

// 一台引擎的一批 IOVA：取它的 VidJobLock，判定，ZAP 时按组优先、组内按 IOVA 先后逐行写。锁内只做判定与寄存器写。
//   返回写进去的笔数（0 = 这一台没有清），*Verdict 给出判定结果
static ULONG
RkgVidShadZapEng (_Inout_ RKG_VID_SHAD_ZAP_CTX *C, _In_ PGPU_DEVICE Dev, _In_ const RKG_VID_SHAD_ZAP_ENG *Z,
                  _In_ ULONG64 Key, _Out_ ULONG *Verdict)
{
  RKG_VID_JOB_ENG *E = &Dev->Vid->Eng[Z->Eng];
  volatile UCHAR  *Win;
  KIRQL            Irql;
  ULONG            Writes = 0ul;
  ULONG            N;
  ULONG            Total;

  *Verdict = RKG_VID_SHAD_ZAP_IDLE;
  if (E->VidJobReady == 0) {
    return 0ul;                                      // 队列还没建：不可能有在执行的作业
  }
  Win = RkgVidSeqWin(Dev, Z->Space, Z->Core);
  KeAcquireSpinLock(&E->VidJobLock, &Irql);
  *Verdict = RkgVidShadZapPick((uint32_t)(InterlockedCompareExchange(&E->VidJobBusy, 0, 0) != 0),
                              RkgVidJobHeadShadPa(Dev, Z->Eng), Key,
                              (uint32_t)(RkgVidEngRunning(Dev, Z->Eng) != FALSE),
                              (uint32_t)(Win != NULL));
  if (*Verdict == RKG_VID_SHAD_ZAP_YES && Win != NULL) {
    Total = (ULONG)Z->Bank->Groups * C->Run.Count;
    for (N = 0ul; N < Total; N++) {
      RKG_VID_SHAD_ZAP_WR W = RkgVidShadZapWrite(Z->Bank, C->Run.Iova, C->Run.Count, N);

      WRITE_REGISTER_ULONG((volatile ULONG *)(Win + W.Off), W.Iova);
      Writes++;
    }
  }
  KeReleaseSpinLock(&E->VidJobLock, Irql);
  return Writes;
}

// 清一批（第 2 版）：先让刚写的表项对 IOMMU 可见，再逐引擎判定并清。攒批的这一层不写日志
static VOID
RkgVidShadZapBatch (_Inout_ RKG_VID_SHAD_ZAP_CTX *C)
{
  ULONG     Eng;
  ULONG     Writes;
  ULONG     Verdict;
  ULONG     Lines = 0ul;
  ULONG     Zapped = 0ul;

  if (C->Run.Count == 0ul) {
    return;
  }
  GpuBarrier();                                       // 表项先对 IOMMU 可见，再清 TLB
  for (Eng = 0ul; Eng < (ULONG)RKG_VID_SHAD_ZAP_ENGINES; Eng++) {
    Writes = RkgVidShadZapEng(C, C->X->Dev, &vidShadZapEng[Eng], C->X->S.DirPa, &Verdict);
    C->Pick[Verdict]++;
    if (Verdict == RKG_VID_SHAD_ZAP_YES) {
      C->Engines++;
      Zapped = 1ul;
    }
    Lines += Writes;
  }
  C->Lines += Lines;
  C->Batches++;
  if (Zapped != 0ul) {
    C->Cleared += (ULONG)C->Run.Count;
  }
  C->Run.Count = 0u;
}

// 清一次（VSI）：AV1 的 IOMMU 只有整表刷新的两笔写（与打开分页、切换页目录中间那一步同一张表），判定与第 2 版相同
static VOID
RkgVidShadZapVsi (_Inout_ RKG_VID_SHAD_ZAP_CTX *C)
{
  PGPU_DEVICE        Dev = C->X->Dev;
  RKG_VID_JOB_ENG   *E = &Dev->Vid->Eng[RKG_VID_ENGINE_AV1];
  RKG_VID_SEQ_STEP   T[RKG_VID_VSI_FLUSH_STEPS];
  volatile UCHAR    *Win;
  KIRQL              Irql;
  ULONG              Verdict;
  ULONG              I;

  if (E->VidJobReady == 0) {
    return;
  }
  Win = RkgVidSeqWin(Dev, RKG_VID_SP_VSI, 0u);
  RkgVidVsiFlushTable(1u, T);
  KeAcquireSpinLock(&E->VidJobLock, &Irql);
  Verdict = RkgVidShadZapPick((uint32_t)(InterlockedCompareExchange(&E->VidJobBusy, 0, 0) != 0),
                              RkgVidJobHeadShadPa(Dev, RKG_VID_ENGINE_AV1), C->X->PtaPa,
                              (uint32_t)(RkgVidEngRunning(Dev, RKG_VID_ENGINE_AV1) != FALSE),
                              (uint32_t)(Win != NULL));
  if (Verdict == RKG_VID_SHAD_ZAP_YES) {
    for (I = 0ul; I < RKG_VID_VSI_FLUSH_STEPS; I++) {
      WRITE_REGISTER_ULONG((volatile ULONG *)(Win + T[I].Off), T[I].Val);
    }
  }
  KeReleaseSpinLock(&E->VidJobLock, Irql);
  C->Pick[Verdict]++;
  if (Verdict == RKG_VID_SHAD_ZAP_YES) {
    C->Engines++;
    C->Cleared += C->Iovas;
    C->Lines += RKG_VID_VSI_FLUSH_STEPS;
    C->Batches++;
  }
}

// 同步引擎每清掉一项调一次（在把表项写成 0 之后）：攒够一批就清这一批
static VOID
RkgVidShadZapSink (_Inout_ void *Ctx, _In_ uint64_t Va)
{
  RKG_VID_SHAD_ZAP_CTX *C = (RKG_VID_SHAD_ZAP_CTX *)Ctx;

  C->Iovas++;
  if (C->Vsi != 0ul) {
    return;                                          // VSI 整表刷一次就够，不必攒 IOVA
  }
  if (RkgVidShadZapPush(&C->Run, Va) != 0u) {
    RkgVidShadZapBatch(C);
  }
}

// 开始一条记录：挂上通知者，清空累计值
static VOID
RkgVidShadZapBegin (_Out_ RKG_VID_SHAD_ZAP_CTX *C, _Inout_ RKG_VID_SHAD_VM *X)
{
  RtlZeroMemory(C, sizeof(*C));
  C->X = X;
  C->Vsi = (X->S.Fmt == RKG_VID_SHAD_FMT_VSI) ? 1ul : 0ul;
  X->S.Zap = RkgVidShadZapSink;
  X->S.ZapCtx = C;
}

// 收尾：清剩下的一批（第 2 版）或整表刷一次（VSI），把累计结果写进 GPU_VIDEO，并在某种判定结果第一次出现时写一行
//   'I' 级汇总（同一原因只在第一次写，之后只计数）。调用者已经做过 dsb
static VOID
RkgVidShadZapFinish (_Inout_ RKG_VID_SHAD_ZAP_CTX *C)
{
  PGPU_DEVICE      Dev = C->X->Dev;
  RKG_VID_SHAD_VM *X = C->X;
  ULONG            V;
  ULONG            New = 0ul;

  X->S.Zap = 0;
  X->S.ZapCtx = 0;
  if (C->Iovas == 0ul) {
    return;                                          // 这条记录没有清掉任何已映射的项
  }
  if (C->Vsi != 0ul) {
    RkgVidShadZapVsi(C);
  } else {
    RkgVidShadZapBatch(C);
  }
  Dev->Vid->ShadZapIova += C->Cleared;
  Dev->Vid->ShadZapLines += C->Lines;
  Dev->Vid->ShadZapBatch += C->Batches;
  for (V = 0ul; V < (ULONG)RKG_VID_SHAD_ZAP_TOTAL; V++) {
    Dev->Vid->ShadZapPick[V] += C->Pick[V];
    if (C->Pick[V] != 0ul && (Dev->Vid->ShadZapShown & (1ul << V)) == 0ul) {
      Dev->Vid->ShadZapShown |= (1ul << V);
      New = 1ul;
    }
  }
  if (New != 0ul) {
    GpuLog('I', "vdec: %s table of process %p (pid %p): cleared %u iova(s) of the TLB on %u engine(s), %u register "
           "write(s) in %u batch(es) (dir %llx); zap %u, idle %u, other job %u, unit off %u, no window %u",
           RkgVidShadWord(X), X->P, X->P->Pid, C->Cleared, C->Engines, C->Lines, C->Batches, X->S.DirPa,
           Dev->Vid->ShadZapPick[RKG_VID_SHAD_ZAP_YES], Dev->Vid->ShadZapPick[RKG_VID_SHAD_ZAP_IDLE],
           Dev->Vid->ShadZapPick[RKG_VID_SHAD_ZAP_OTHER], Dev->Vid->ShadZapPick[RKG_VID_SHAD_ZAP_OFF],
           Dev->Vid->ShadZapPick[RKG_VID_SHAD_ZAP_NOWIN]);
  }
}

// 对一份影子做一条分页记录。Ram 是上级同步要用的物理内存表（由钩子统一取一次、两份共用；叶级同步不用，为 NULL）。
//   UPDATE_PAGE_TABLE：级 0 按叶级同步（Tab 是刚写完的叶表，项是 GPU 页表里的原值）；级 1～3 按上级同步——
//     置无效的项清掉覆盖范围，置有效的项从该项指向的子表起重走。
//   COPY_PAGE_TABLE_ENTRIES：这条记录没有 VA、级恒为 0，定位不到槽号，只能把 4 GiB 以下的整张影子清空，之后由
//     叶级写入补齐（design.md 的"复制页表项"）。Src 是源表、Dst 是目标表的地址，只进日志。
_IRQL_requires_(PASSIVE_LEVEL)
static VOID
RkgVidShadHookOne (_In_ RKG_VID_SHAD_VM *X, _In_opt_ PPHYSICAL_MEMORY_RANGE Ram, _In_ UINT32 Op, _In_ ULONG64 FirstVa,
                   _In_ UINT32 Count, _In_ UINT32 Level, _In_opt_ const volatile ULONG64 *Tab, _In_ UINT32 StartIndex,
                   _In_opt_ const VOID *Src, _In_opt_ const VOID *Dst)
{
  RKG_VID_SHAD_RES     Res;
  RKG_VID_SHAD_ZAP_CTX Zap;
  ULONG                Cleared;
  BOOLEAN              Upper;

  RtlZeroMemory(&Res, sizeof(Res));
  if (Op == RKG_POP_COPY_PAGE_TABLE_ENTRIES) {
    RkgVidShadZapBegin(&Zap, X);
    Cleared = RkgVidShadClearAll(&X->S, &Res);
    GpuBarrier();
    RkgVidShadZapFinish(&Zap);
    X->Dev->Vid->ShadClear += Cleared;
    X->Dev->Vid->ShadCopyClear++;
    GpuLog((X->Dev->Vid->ShadCopyClear <= RKG_VID_SHAD_LOG_FIRST) ? 'W' : 'D',
           "vdec: %s table of process %p (pid %p): COPY_PAGE_TABLE_ENTRIES %u entries from source table %p to "
           "target table %p (no process, level 0, no VA): cleared %u entries below 4 GiB, the target table cannot be "
           "located by process or slot; later leaf writes fill the shadow again (n=%u cleared, clear %u, dir %llx)",
           RkgVidShadWord(X), X->P, X->P->Pid, Count, Src, Dst, Cleared, X->Dev->Vid->ShadClear, X->Dev->Vid->ShadCopyClear,
           X->S.DirPa);
    return;
  }
  if (Op != RKG_POP_UPDATE_PAGE_TABLE || Tab == NULL || Count == 0u) {
    return;
  }
  RkgVidShadZapBegin(&Zap, X);
  Upper = (Level != 0u) ? TRUE : FALSE;
  if (Upper) {
    X->Ram = Ram;                                    // 上级项重走要按物理地址读 VidMm 的表页；叶级同步不读
    (VOID)RkgVidShadUpper(&X->S, FirstVa, StartIndex, Count, Level, Tab, (uint64_t)X->P->ResvStart,
                          (uint64_t)X->P->ResvSize, &Res);
  } else {
    (VOID)RkgVidShadLeaf(&X->S, FirstVa, StartIndex, Count, Tab, (uint64_t)X->P->ResvStart,
                         (uint64_t)X->P->ResvSize, &Res);
  }
  X->Ram = NULL;
  GpuBarrier();                                      // dsb sy：表页是写合并映射，写完 dsb 即可见（不做 DC 清理）
  RkgVidShadZapFinish(&Zap);                         // 剩下的一批（或 VSI 的整表一次）：表项已经可见
  if (Res.Cleared != 0u) {
    X->Dev->Vid->ShadClear += Res.Cleared;
  }
  if (Upper) {
    X->Dev->Vid->ShadWalk += Res.Walked;
  } else {
    X->Dev->Vid->ShadSync += Res.Pages + Res.Cleared;
  }
  if (Res.Mismatch != 0u) {
    X->Dev->Vid->ShadMismatch++;
    if (X->LogMismatch == 0u) {
      X->LogMismatch = 1u;
      GpuLog('W', "vdec: %s sync skipped: process %p (pid %p): first PTE va %llx and start index %u disagree (level "
             "%u, %u entries): the shadow is not written (n=%u, dir %llx)", RkgVidShadWord(X), X->P, X->P->Pid, FirstVa,
             StartIndex, Level, Count, X->Dev->Vid->ShadMismatch, X->S.DirPa);
    }
    return;
  }
  if (Res.ReadFail != 0u) {
    X->Dev->Vid->ShadReadFail += Res.ReadFail;
    if (X->LogReadFail == 0u) {
      X->LogReadFail = 1u;
      GpuLog('E', "vdec: %s table of process %p (pid %p): reading GPU page table pa %llx failed (level %u, va %llx); "
             "that range is treated as unmapped (n=%u, dir %llx)", RkgVidShadWord(X), X->P, X->P->Pid, Res.ReadFailPa,
             Level, FirstVa, X->Dev->Vid->ShadReadFail, X->S.DirPa);
    }
  }
  if (Res.PageFail != 0u) {
    X->Dev->Vid->ShadPageFail += Res.PageFail;
    if (X->LogPageFail == 0u) {
      X->LogPageFail = 1u;
      GpuLog('E', "vdec: %s table of process %p (pid %p): page table allocation failed at va %llx, status 0x%08x "
             "(level %u): that page is not written (n=%u, dir %llx)", RkgVidShadWord(X), X->P, X->P->Pid, Res.PageFailVa,
             (ULONG)Res.PageFailSt, Level, X->Dev->Vid->ShadPageFail, X->S.DirPa);
    }
  }
  RkgVidShadLogPageHigh(X, Level, &Res);
  if (Res.Clipped != 0u) {
    X->Dev->Vid->ShadClipped++;
    GpuLog((X->Dev->Vid->ShadClipped <= RKG_VID_SHAD_LOG_FIRST) ? 'W' : 'D',
           "vdec: %s sync: process %p: range va %llx +%u entries clipped at 0xFFE00000 or 4 GiB (n=%u)", RkgVidShadWord(X),
           X->P, FirstVa, Count, X->Dev->Vid->ShadClipped);
  }
  if (Upper) {
    GpuLog('D', "vdec: %s rewalk: process %p level %u va %llx +%u: %u pages written, %u cleared, %u pages walked, "
           "%u read failures", RkgVidShadWord(X), X->P, Level, FirstVa, Count, Res.Pages, Res.Cleared, Res.Walked,
           Res.ReadFail);
  }
}

// 分页执行路径的钩子（PASSIVE，在 RkgPgExecUpdate / RkgPgExecCopy 里调用；原型在 vmmu.h）。
//   对进程存在的每一份影子各做一次（第 2 版在前、VSI 在后，次序由 RkgVidShadSetPlan 给出）：两份是同一份 GPU
//   页表的影子，同一条记录都要同步；只有一份时行为与那一份单独存在时相同。上级同步的物理内存表只取一次，两份共用。
//   进程还没有任何影子时一条记录都不碰：建在第一个视频上下文，此时该进程不可能有视频作业。
//   读表失败按不映射处理、只写第一次原因行，不判整次同步失败。
_IRQL_requires_(PASSIVE_LEVEL)
VOID
RkgVidShadHook (_In_ PGPU_DEVICE Dev, _In_opt_ PRKG_PROCESS P, _In_ UINT32 Op, _In_ ULONG64 FirstVa, _In_ UINT32 Count,
                _In_ UINT32 Level, _In_opt_ const volatile ULONG64 *Tab, _In_ UINT32 StartIndex, _In_opt_ const VOID *Src,
                _In_opt_ const VOID *Dst)
{
  RKG_VID_SHAD_VM       *Xv2;
  RKG_VID_SHAD_VM       *Xvsi;
  RKG_VID_SHAD_SET_PLAN Plan;
  PPHYSICAL_MEMORY_RANGE Ram = NULL;
  ULONG                  I;

  if (P == NULL) {
    // 不带进程的记录：只有 COPY_PAGE_TABLE_ENTRIES（DXGK_BUILDPAGINGBUFFER_COPY_RANGE 没有 hProcess
    //   [SDK: shared/d3dkmddi.h]）。目的表属于哪个进程定位不到，对本设备全部进程的影子各清一次
    if (Op == RKG_POP_COPY_PAGE_TABLE_ENTRIES && Dev != NULL) {
      RKG_VID_SHAD_VM *X;

      for (X = (RKG_VID_SHAD_VM *)Dev->Vid->VidShadAll; X != NULL; X = X->AllNext) {
        RkgVidShadHookOne(X, NULL, Op, FirstVa, Count, Level, Tab, StartIndex, Src, Dst);
      }
    }
    return;
  }
  Xv2 = RkgVidShadGet(P);
  Xvsi = RkgVidShadGetVsi(P);
  Plan = RkgVidShadSetPlan(((Xv2 != NULL && Xv2->Dev == Dev) ? 1u : 0u),
                           ((Xvsi != NULL && Xvsi->Dev == Dev) ? 1u : 0u));
  if (Plan.Count == 0u) {
    return;
  }
  if (Op == RKG_POP_UPDATE_PAGE_TABLE && Level != 0u && Tab != NULL && Count != 0u) {
    Ram = MmGetPhysicalMemoryRanges();               // 上级项重走要按物理地址读表；叶级同步不取
  }
  for (I = 0u; I < Plan.Count; I++) {
    RKG_VID_SHAD_VM *X = (Plan.Set[I] == RKG_VID_SHAD_SET_VSI) ? Xvsi : Xv2;

    if (X != NULL) {
      RkgVidShadHookOne(X, Ram, Op, FirstVa, Count, Level, Tab, StartIndex, Src, Dst);
    }
  }
  if (Ram != NULL) {
    ExFreePool(Ram);
  }
}

// 一份影子的格式（扣留按它配对：第 2 版交给 vdec0 与编码核 0 登记的项，VSI 交给 AV1 登记的项）
static uint32_t
RkgVidShadFmtOf (_In_ const RKG_VID_SHAD_VM *X)
{
  return (X->S.Fmt == RKG_VID_SHAD_FMT_VSI) ? RKG_VID_HELD_FMT_VSI : RKG_VID_HELD_FMT_V2;
}

// 按 RkgVidShadRelPlan 给出的次序逐步还页（先页表页、再目录、VSI 最后 PTA 页），释放外壳对象。不读进程对象：
//   交出之后进程对象可能已经释放。返回已还的页表页张数。
static uint32_t
RkgVidShadFreeObj (_Inout_ RKG_VID_SHAD_VM *X)
{
  // 交给扣留项时已经摘下；还没摘的（进程销毁时当场还）在这里摘。调用者持 PagingLock，或这一份已经不在链上
  if (X->AllNext != NULL || (RKG_VID_SHAD_VM *)X->Dev->Vid->VidShadAll == X) {
    RkgVidShadAllUnlink(X);
  }
  RKG_VID_SHAD_REL_PLAN Plan;
  uint32_t              Freed = 0u;
  ULONG                 I;
  BOOLEAN               Vsi = (X->S.Fmt == RKG_VID_SHAD_FMT_VSI) ? TRUE : FALSE;

  Plan = RkgVidShadRelPlan((Vsi != FALSE) ? 0u : 1u, (Vsi != FALSE) ? 1u : 0u);
  for (I = 0; I < Plan.Count; I++) {
    RkgVidShadFreeStep(&X->S, &X->Pta, X->PtaPa, Plan.Stage[I], &Freed);
  }
  X->Magic = 0;
  ExFreePoolWithTag(X, RKG_POOL_TAG);
  return Freed;
}

// 扣留项的分配与登记分两步（vdec.c 的清队列）：取 VidJobLock 之前在 PASSIVE 分配一项（RkgVidShadHoldAlloc），清掉正在
//   执行的队首时在 VidJobLock 之内登记（RkgVidShadHoldPut），没用上就释放（RkgVidShadHoldFree）。登记必须在摘下队首的
//   同一段临界区里：放锁之后才登记的话，并发的 DestroyProcess 可能在这一段里清完本进程的队列、交还影子，找不到扣留项就
//   把单元仍在按它访存的那一份还掉。
//   量级：交出时一份 = 目录页 4 KiB + 该进程已分配的页表页（每张 4 KiB，最多 1024 张）+ 外壳对象约 32 KiB。
PVOID
RkgVidShadHoldAlloc (VOID)
{
  return ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(RKG_VID_SHAD_HELD), RKG_POOL_TAG);
}

VOID
RkgVidShadHoldFree (PVOID Rec)
{
  if (Rec != NULL) {
    ExFreePoolWithTag(Rec, RKG_POOL_TAG);
  }
}

// 登记一项（任意 IRQL <= DISPATCH；调用者通常持本引擎的 VidJobLock，VidShadHeldLock 是叶子锁）。不写日志：调用者放锁之后
//   写。返回登记之后链上的项数
LONG
RkgVidShadHoldPut (PGPU_DEVICE Dev, PVOID Rec, ULONG EngIx, ULONG Fmt, ULONG64 VmSeq, ULONG Pid, UINT Fence)
{
  RKG_VID_SHAD_HELD *H = (RKG_VID_SHAD_HELD *)Rec;
  KIRQL              Irql;
  LONG               N;

  RtlZeroMemory(H, sizeof(*H));
  H->EngIx = EngIx;
  H->Fmt = Fmt;
  H->Pid = Pid;
  H->VmSeq = VmSeq;
  H->Fence = Fence;
  KeAcquireSpinLock(&Dev->Vid->VidShadHeldLock, &Irql);
  RkgVidHeldPush((RKG_VID_SHAD_HELD **)&Dev->Vid->VidShadHeldList, H);
  N = InterlockedIncrement(&Dev->Vid->VidShadHold);
  InterlockedExchange(&Dev->Vid->VidShadHoldPid, (LONG)Pid);
  InterlockedExchange(&Dev->Vid->VidShadHoldFence, (LONG)Fence);
  KeReleaseSpinLock(&Dev->Vid->VidShadHeldLock, Irql);
  (VOID)InterlockedIncrement(&Dev->Vid->VidShadHoldCount);
  return N;
}

BOOLEAN
RkgVidShadHeldOn (PGPU_DEVICE Dev, ULONG EngIx)
{
  KIRQL   Irql;
  BOOLEAN Found;

  KeAcquireSpinLock(&Dev->Vid->VidShadHeldLock, &Irql);
  Found = (RkgVidHeldCountOn((const RKG_VID_SHAD_HELD *)Dev->Vid->VidShadHeldList, EngIx) != 0u) ? TRUE : FALSE;
  KeReleaseSpinLock(&Dev->Vid->VidShadHeldLock, Irql);
  return Found;
}

// 引擎 EngIx（或 RKG_VID_SHAD_ENG_ALL）的单元已经停下之后调用（PASSIVE）：摘下这个引擎的全部项。进程已交出、链上不再有
//   别的项拿着的那一份还回表页缓存，写一行 I；别的引擎的项还拿着它时只撤掉这一项（那个引擎停下之后还），写一行 D；
//   进程还没交出的只撤掉登记（进程销毁时按平常的路径还），写一行 D。
VOID
RkgVidShadReleaseHeldEng (PGPU_DEVICE Dev, ULONG EngIx)
{
  RKG_VID_SHAD_HELD *Mine;
  RKG_VID_SHAD_HELD *H;
  KIRQL              Irql;
  uint32_t           Taken = 0u;

  KeAcquireSpinLock(&Dev->Vid->VidShadHeldLock, &Irql);
  Mine = RkgVidHeldTake((RKG_VID_SHAD_HELD **)&Dev->Vid->VidShadHeldList, (uint32_t)EngIx, &Taken);
  InterlockedExchangeAdd(&Dev->Vid->VidShadHold, -(LONG)Taken);
  KeReleaseSpinLock(&Dev->Vid->VidShadHeldLock, Irql);
  while (Mine != NULL) {
    H = Mine;
    Mine = H->Next;
    if (H->Shad != NULL) {
      RKG_VID_SHAD_VM *X = (RKG_VID_SHAD_VM *)H->Shad;
      ULONG64          DirPa = X->S.DirPa;
      uint32_t         Freed = RkgVidShadFreeObj(X);

      Dev->Vid->ShadRelease++;
      GpuLog('I', "vdec: the held shadow table is returned after the reset: pid %p, engine %lu, fence %u, dir %llx, %u page "
             "table(s) (n=%lu)", (PVOID)(ULONG_PTR)H->Pid, H->EngIx, H->Fence, DirPa, Freed, Dev->Vid->ShadRelease);
    } else if (H->Kept != 0u) {
      GpuLog('D', "vdec: the shadow page table hold of pid %p on engine %lu (fence %u) is dropped: another engine sharing "
             "that table still holds it and returns it after that engine stops", (PVOID)(ULONG_PTR)H->Pid, H->EngIx,
             H->Fence);
    } else {
      GpuLog('D', "vdec: the shadow page table hold of pid %p on engine %lu (fence %u) is dropped: the process still owns "
             "it, its destroy returns the pages as usual", (PVOID)(ULONG_PTR)H->Pid, H->EngIx, H->Fence);
    }
    ExFreePoolWithTag(H, RKG_POOL_TAG);
  }
}

// 进程销毁时这一份是否被扣留：凡是 {本份的格式、本进程 VM 的 RKG_VM.Seq、还没交出} 的项都取得这一份（不还页）。
//   返回取得它的项数（0 = 没被扣留）
static uint32_t
RkgVidShadHandOver (_In_ RKG_VID_SHAD_VM *X, _In_ ULONG64 VmSeq)
{
  PGPU_DEVICE Dev = X->Dev;
  KIRQL       Irql;
  uint32_t    N;

  KeAcquireSpinLock(&Dev->Vid->VidShadHeldLock, &Irql);
  N = RkgVidHeldHandOver((RKG_VID_SHAD_HELD *)Dev->Vid->VidShadHeldList, RkgVidShadFmtOf(X), (uint64_t)VmSeq, X);
  KeReleaseSpinLock(&Dev->Vid->VidShadHeldLock, Irql);
  return N;
}

// 还一份影子：按 RkgVidShadRelPlan 给出的次序逐步还页（先页表页、再目录、VSI 最后 PTA 页）。清掉进程对象上
//   这一份的两个字段，写一行 I。第 2 版的行文与只有第 2 版时逐字相同；VSI 另写 pta。
static VOID
RkgVidShadReleaseOne (_Inout_ RKG_VID_SHAD_VM *X)
{
  PGPU_DEVICE           Dev = X->Dev;
  uint32_t              Freed;
  BOOLEAN               Vsi = (X->S.Fmt == RKG_VID_SHAD_FMT_VSI) ? TRUE : FALSE;
  ULONG64               DirPa = X->S.DirPa;
  ULONG64               PtaPa = X->PtaPa;
  PRKG_PROCESS          P = X->P;

  Freed = RkgVidShadFreeObj(X);
  X = NULL;
  Dev->Vid->ShadRelease++;
  if (Vsi != FALSE) {
    GpuLog('I', "vdec: av1 shadow table for pid %p released: pta %llx, dir %llx, %u page tables and the PTA page "
           "returned (n=%u, synced %u pages, walked %u, cleared %u, %u read failures, %u allocation failures)", P->Pid,
           PtaPa, DirPa, Freed, Dev->Vid->ShadRelease, Dev->Vid->ShadSync, Dev->Vid->ShadWalk, Dev->Vid->ShadClear,
           Dev->Vid->ShadReadFail, Dev->Vid->ShadPageFail);
    P->VidShadVsi = NULL;
    P->VidShadVsiPta = 0ull;
  } else {
    GpuLog('I', "vdec: shadow table for pid %p released: dir %llx, %u page tables returned (n=%u, synced %u pages, walked "
           "%u, cleared %u, %u read failures, %u allocation failures)", P->Pid, DirPa, Freed, Dev->Vid->ShadRelease,
           Dev->Vid->ShadSync, Dev->Vid->ShadWalk, Dev->Vid->ShadClear, Dev->Vid->ShadReadFail, Dev->Vid->ShadPageFail);
    P->VidShad = NULL;
    P->VidShadPa = 0ull;
  }
}

// 进程销毁时交出或释放它的影子页表：按 RkgVidShadSetPlan 的次序逐份处理（第 2 版在前、VSI 在后），没有的那一份跳过。
//   每一份各自判断：被用它访存的某个引擎扣留（vid_reset.c 的清队列（RkgVidJobPurge）清掉了该进程正在执行的作业；
//   第 2 版看 vdec0、编码核 0、vdec1 与编码核 1，VSI 看 AV1；按进程 VM 的 RKG_VM.Seq 认，不按进程号）→ 交给全部这样的
//   扣留项，不还页，写一行 W，等这些引擎都复位或下电之后由最后一个的 RkgVidShadReleaseHeldEng 还；没被扣留 → 按 RkgVidShadRelPlan 的步骤还页。
//   由 ddi.c 的 RkgDxgkDestroyProcess 在清掉本进程的视频作业之后、RkgVmProcessDestroy 之前调用，调用者持 PagingLock：
//   已经进了钩子的分页记录先跑完，之后不会再有记录往已还给表页缓存的页里写（那张页可能已分给别的进程的 KMD
//   叶表）。原型在 vmmu.h（定义处与 ddi.c 都包含它，签名不一致时编译报错）。
_IRQL_requires_(PASSIVE_LEVEL)
VOID
RkgVidShadRelease (_In_opt_ PRKG_PROCESS P)
{
  RKG_VID_SHAD_SET_PLAN Plan;
  ULONG                 I;
  ULONG64               VmSeq;

  if (P == NULL) {
    return;
  }
  VmSeq = (P->Vm != NULL) ? P->Vm->Seq : 0ull;       // 扣留项按 VM 序号认归属（进程号只进日志）
  Plan = RkgVidShadSetPlan((P->VidShad != NULL) ? 1u : 0u, (P->VidShadVsi != NULL) ? 1u : 0u);
  for (I = 0u; I < Plan.Count; I++) {
    BOOLEAN          Vsi = (Plan.Set[I] == RKG_VID_SHAD_SET_VSI) ? TRUE : FALSE;
    RKG_VID_SHAD_VM *X = Vsi ? RkgVidShadGetVsi(P) : RkgVidShadGet(P);

    if (X == NULL) {
      continue;
    }
    {
      // 交出之后复位路径随时可能还掉 X：日志要的字段先取，进程对象上的两个字段先清（钩子在 PagingLock 下，看不到它）
      const char *Word = RkgVidShadWord(X);
      ULONG64     DirPa = X->S.DirPa;
      uint32_t    Holders;

      if (Vsi) {
        P->VidShadVsi = NULL;
        P->VidShadVsiPta = 0ull;
      } else {
        P->VidShad = NULL;
        P->VidShadPa = 0ull;
      }
      RkgVidShadAllUnlink(X);                        // 进程已销毁：之后的页表更新（含不带进程的 COPY）不再同步它
      Holders = RkgVidShadHandOver(X, VmSeq);
      if (Holders != 0u) {
        GpuLog('W', "vdec: process %p (pid %p) destroyed: its %s table (dir %llx) is held by %u engine record(s) instead of "
               "being returned (the unit may still read it); it is returned after those engines are reset or powered off",
               P, P->Pid, Word, DirPa, Holders);
      } else {
        RkgVidShadReleaseOne(X);
      }
    }
  }
}
