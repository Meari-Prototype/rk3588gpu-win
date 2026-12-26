// dispout_blt.c：内核态 Blt / ColorFill Present——Present 里校验并记录，空上下文的提交里用 CPU 执行。
// 文档：DSP-PRES-BLT
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 依据：
//   * DXGKARG_PRESENT 的联合体在 WDDM 1.2+ 的 Blt/ColorFill 路径上是 pAllocationInfo（DXGK_PRESENTALLOCATIONINFO[]）
//     [SDK: d3dkmddi.h 的 DXGKARG_PRESENT、DXGK_PRESENTALLOCATIONINFO]；按 pAllocationList 解释时 handle 读成 0、段号读成 16，
//     按 pAllocationInfo 解释后两个打开句柄都能经 RkgAllocQueryOpen 认出。仅按 pAllocationInfo 解释，读哪几项按
//     标志定（项数不参与），见 RkgDispBltProbeLayout。
//   * 系统在联合体里给的 SegmentId 在开发板实测为 0（目的 PhysicalAddress 也是 0）；分配记录里的段是 #1 目的 2、
//     #2 源 1。Present 的段校验与日志改用分配记录（PreferredSeg/ResSeg），系统值仅用于对照日志。
//   * 源是标准分配 #2（SHADOWSURFACE，段 1，1920x1080，fmt 21，pitch 7680），目的是 #1（SHAREDPRIMARYSURFACE，
//     段 1，同一几何）；源没有 ResAddr（#1/#2 都没走 NOTIFY_RESIDENCY），所以按 GPU VA
//     走分页进程页表取物理页，做法与 paging.c 的 RkgPgVirtToPa/RkgPgVirtSysMap 相同。
//   * 执行时按走表得到的 PA 走系统内存一侧的 MDL，写当前物理页。退役连续块之后扫描缓冲在光圈的 IOVA 空间，
//     没有可扫描块可对，源与目的一律走这一支。
//   * 这些页属于 VidMm（光圈段里的分配），本驱动没有可以锁住它们的地址：DXGK_PRESENTALLOCATIONINFO 只给 GPU VA 与
//     物理地址、不给 CPU 地址 [SDK: shared/d3dkmddi.h 的 DXGK_PRESENTALLOCATIONINFO]；活得比一次 DDI 更长的 VidMm
//     MDL 也拿不到（MAP_APERTURE_SEGMENT 的 pMdl 是那次调用的入参），MmProbeAndLockPages 又需要一个这些页的内核 VA，
//     MmGetVirtualForPhysical 在 ARM64 上给的是用户进程地址。于是两个方向分开做：
//       - **源按物理地址读**（RkgDispBltReadVa）：逐页走表取物理地址，页内一次 MmCopyMemory(MM_COPY_MEMORY_PHYSICAL)
//         读进一个非分页中转缓冲。不建 MDL、不建系统映射、不借 MDL_PAGES_LOCKED，Driver Verifier 的 0xC4/0x85 在
//         这一侧无从触发；页在真正读之前才走表，走表与读之间只有一次拷贝的距离。读回来的字节不足就判失败 —— 失败的那
//         一行与它之后的行都不写，已经写进目的的行不回滚（先例见 bstor.c 的"先读一次，读不全就不写"）。要连前面已写的
//         行都不落地，得先把整个矩形读进中转缓冲，那要 Width×4×Height 的非分页内存（4K 一行 8 KB、一屏 33 MB），不做。
//       - **目的先走驱动自留区**：paging.c 的 RkgPgOwnMap 给出一块驱动自己的页（MmAllocatePagesForMdlEx 给的页已锁、
//         映射只建一次）。目的页整段落在这块里时直接按块内的映射写 —— 不建 MDL、不自置也不借 MDL_PAGES_LOCKED，
//         Driver Verifier 的 0xC4/0x85 在这一侧无从触发，页也不会在建映射与写之间被 VidMm 收回（页本来就归本驱动）。
//         这块区由 RkgDispBltOwnEnsure 在第一次执行时建一次（PASSIVE），不每帧建。
//       - **目的页不属于自留区时回退**：目的表面归 VidMm（`DXGK_PRESENTALLOCATIONINFO` 只给打开句柄、GPU VA 与物理
//         地址），没有按物理地址写的入口 —— MmCopyMemory 的目标是虚拟地址
//         [参考: WDK 的 km/ntddk.h 里 MmCopyMemory 的声明，TargetAddress 是 _Out_writes_bytes_ PVOID]，于是这一侧自建
//         MDL 并借 MDL_PAGES_LOCKED：Driver Verifier 在 MmMapLockedPages* 处报 0xC4/0x85，页在建映射与写之间被 VidMm
//         回收时映射悬空。回退这一支把窗口压到最小：借来的标志只在一次映射内存在（RkgDispBltSysUnmap 收尾时清），映射
//         建好立刻重走页表复核（RkgDispBltSysMapVerify），对不上就拆映射、按独立原因失败；第一次进来写一行 'W' 说明
//         为什么退到这里（带自留区那一侧给的原因）。
//     把整条拷贝交给 GPU 是另一条路（要空上下文有硬件队列），不在本文件。
//   * Present 不写 DMA 缓冲时，系统在返回后核 DMA 长度并记 triage 9448/9497，随后的空提交 DmaBufferSize 为 0；
//     因此 Present 写一条 16 B 的标记命令并前移 pDmaBuffer，RkgSubmitNull 只按私有数据记录判断是否执行。
//   * 执行行带第一个 op 的两组抽样——拷贝前源矩形、拷贝/填充后目的矩形各 8×8 个点的非零像素数。
//     开发板实测 Linkr 全黑时用它分清源本来就黑还是写错了地方。源抽样与拷贝走同一条按物理地址读的路
//     （RkgDispBltSampleRectVa 逐抽样行读进中转缓冲），目的抽样读已映射的内存；两处都不另外建映射。
//   * RkgDispBltQueryMapped 把同一套走表导出给 ddi.c，普通上下文的 Blt 被拒时查源、目的与 DMA 缓冲
//     在应用进程里有没有映射。只读，不改页表。
//   * 拷贝在 RkgSubmitNull 的 PagingLock 下、RkgRetireCompleteNow 之前做：这是该 DMA 缓冲按序"执行"的位置，
//     同一空上下文此前提交的 Present 都已处理完。
//
// 只支持线性布局的 32 位 RGB（D3DDDIFMT_A8R8G8B8 / X8R8G8B8）、不拉伸、不旋转、不做色键；其余标志、AFBC 与其他
// 布局、其余格式在 Present 返回 STATUS_NOT_SUPPORTED，参数缺失/越界/段不认识返回 STATUS_INVALID_PARAMETER（与
// PresentationCaps 一致）。
#include "wddmif.h"          // render.h 的 RKG_PROCESS/PRKG_PT_QUERY 与 RkgProcessQueryPt
#include "dispout.h"
#include "host_gdi.h"        // RkgGpuGdiRecRegister：写好的 'DBLT' 记录当场登记（转调 hwq.c 的 RkgHwqGdiRecRegister）
#include "vopmmu.h"          // 就绪位：就绪时表面在光圈的 IOVA 空间，CPU 一律经分页进程页表与 MDL 访问

// ---- 页表与日志常量 -------------------------------------------------------------------------------------------------
#define RKG_DISP_BLT_PT_ENTRIES   512u
#define RKG_DISP_BLT_PT_LEVELS    4u
#define RKG_DISP_BLT_PAGE_SIZE    0x1000ull
#define RKG_DISP_BLT_LOG_FIRST    8u
#define RKG_DISP_BLT_LOG_EVERY    256u
#define RKG_DISP_BLT_SEG_LOG_FIRST 16u
#define RKG_DISP_BLT_SEG_LOG_EVERY 256u
// 目的侧自留区（paging.c 的 RkgPgOwnOpen）请求的块长：一块 4K 表面的字节数（3840×2160×4 = 31.6 MiB）取整到 MiB。
#define RKG_DISP_BLT_OWN_BYTES      (32ull << 20)
// 执行行里的像素抽样。固定 8×8 个点，点按矩形宽高均分；只读已映射的内存，不另外映射。
#define RKG_DISP_BLT_SAMPLE_GRID   8u
#define RKG_DISP_BLT_SAMPLE_POINTS (RKG_DISP_BLT_SAMPLE_GRID * RKG_DISP_BLT_SAMPLE_GRID)

// 页表走表缓存 RKG_DISP_BLT_WALK（dispout.h）：根表 PA + 最近读过的叶表整页。同一 2 MiB 区的连续页只读一次表页。
C_ASSERT(RKG_DISP_BLT_PT_ENTRIES == 512u);   // 与 dispout.h 的 RKG_DISP_BLT_WALK.Pte[512] 同一页（4 KiB / 8 B）

static volatile LONG RkgDispBltExecSeq;                    // 执行日志序号（只用于限频与行里的 #N）
static volatile LONG RkgDispBltPresentSeq;                 // Present 段号对照日志的序号（只用于限频）
static volatile LONG RkgDispBltSysMapWarned;                // 借 MDL_PAGES_LOCKED 的那一行写过没有（只写第一次）
static volatile LONG RkgDispBltOwnUsed;                     // 目的走自留区的那一行写过没有（只写第一次）
static volatile LONG RkgDispBltOwnMissed;                   // 目的不在自留区、退回自建 MDL 的原因写过没有（只写第一次）
static volatile LONG64 RkgDispBltSysMapMovedPages;          // 建好映射后复核时已经换走的页数
static volatile LONG RkgDispBltSysMapMovedSeq;              // 复核失败（拆映射）的次数（前几次写原因，之后只计数）
static volatile LONG RkgDispBltCountsSeen[3];              // 已记过分配项数的种类：0 = Blt、1 = ColorFill、2 = 其它

// ---- 物理页访问 -----------------------------------------------------------------------------------------------------

// [Pa, Pa+Bytes) 整段在 Windows 管的物理内存里才读：描述符可能指向 MMIO 或保留区，读安全区会外部中止。
static BOOLEAN
RkgDispBltPaIsRam (_In_ const PHYSICAL_MEMORY_RANGE *Ram, _In_ ULONG64 Pa, _In_ ULONG64 Bytes)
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

// 按物理地址读 [Pa, Pa+Bytes)（8 对齐、不跨页、在物理内存表里才读）。PASSIVE（MmCopyMemory 到 APC）。
static _Success_(return != FALSE) BOOLEAN
RkgDispBltReadPhys (_In_ const RKG_DISP_BLT_WALK *W, _In_ ULONG64 Pa,
                    _Out_writes_bytes_(Bytes) PVOID Buf, _In_ ULONG Bytes)
{
  MM_COPY_ADDRESS Src;
  SIZE_T          Got = 0;

  if (Bytes == 0 || (Pa & 7u) != 0 || (Pa & (RKG_DISP_BLT_PAGE_SIZE - 1)) + Bytes > RKG_DISP_BLT_PAGE_SIZE ||
      Pa >= MCUPT_OA_LIMIT || !RkgDispBltPaIsRam(W->Ram, Pa, Bytes)) {
    return FALSE;
  }
  RtlZeroMemory(&Src, sizeof(Src));
  Src.PhysicalAddress.QuadPart = (LONGLONG)Pa;
  return (BOOLEAN)(NT_SUCCESS(MmCopyMemory(Buf, Src, Bytes, MM_COPY_MEMORY_PHYSICAL, &Got)) && Got == Bytes);
}

// 一个 GPU VA（48 位、4 级 × 9 位）→ 物理地址。叶表按页缓存：同一 2 MiB 区的连续页只读一次表页。
static BOOLEAN
RkgDispBltVirtToPa (_Inout_ RKG_DISP_BLT_WALK *W, _In_ ULONG64 Va, _Out_ ULONG64 *Pa)
{
  ULONG64 Table;
  ULONG64 Desc;
  ULONG   Idx;
  ULONG   Lvl;

  *Pa = 0;
  if (W->Root == 0 || Va >= MCUPT_IA_LIMIT) {
    return FALSE;
  }
  Table = W->Root;
  for (Lvl = 0; Lvl + 1 < RKG_DISP_BLT_PT_LEVELS; Lvl++) {
    Idx = (ULONG)((Va >> (39u - 9u * Lvl)) & (ULONG64)(RKG_DISP_BLT_PT_ENTRIES - 1));
    if (!RkgDispBltReadPhys(W, Table + (ULONG64)Idx * 8u, &Desc, (ULONG)sizeof(Desc)) ||
        (Desc & MCUPT_DESC_TYPE_MASK) != MCUPT_DESC_TABLE) {
      return FALSE;
    }
    Table = Desc & MCUPT_PA_MASK;
    if (Table == 0) {
      return FALSE;
    }
  }
  if (W->Leaf != Table) {
    W->Leaf = 0;                                       // 读失败时不能让旧缓存配新表 PA
    if (!RkgDispBltReadPhys(W, Table, W->Pte, (ULONG)sizeof(W->Pte))) {
      return FALSE;
    }
    W->Leaf = Table;
  }
  Idx = (ULONG)((Va >> 12) & (ULONG64)(RKG_DISP_BLT_PT_ENTRIES - 1));
  Desc = W->Pte[Idx];
  if ((Desc & MCUPT_DESC_TYPE_MASK) != MCUPT_DESC_TABLE) {
    return FALSE;                                      // 无效项或大页（GPUMMUCAPS 不报大页）
  }
  *Pa = (Desc & MCUPT_PA_MASK) | (Va & (RKG_DISP_BLT_PAGE_SIZE - 1));
  return TRUE;
}

// 系统内存一侧 [Va, Va+Bytes) 按物理地址读进 Buf：逐页走表取物理地址，页内一次 MmCopyMemory(MM_COPY_MEMORY_PHYSICAL)。
// 不建 MDL、不建系统映射、不借 MDL_PAGES_LOCKED —— 源这一侧因此不受 Driver Verifier 的 0xC4/0x85 约束（见文件头）。
// 逐页走表（而不是走一次整个矩形）是因为只读这一次拷贝真正要的那一页，走表与读之间不留窗口；走表缓存让同一
// 2 MiB 区的连续页只读一次表页。返回 FALSE 时 *WhyOut 给原因，Buf 里可能已有前面几页的内容；调用方据此判失败，只
// 是不写这一行，已经写进目的的行不回滚（整块读要 Width×4×Height 的非分页内存，不做）。PASSIVE（MmCopyMemory 不高于
// APC_LEVEL）。
_Success_(return != FALSE) BOOLEAN
RkgDispBltReadVa (_Inout_ PRKG_DISP_BLT_WALK W, _In_ ULONG64 Va, _In_ ULONG64 Bytes,
                  _Out_writes_bytes_(Bytes) PVOID Buf, _Out_ PCSTR *WhyOut)
{
  ULONG64 Done = 0;

  if (WhyOut != NULL) {
    *WhyOut = "ok";
  }
  if (W == NULL || Buf == NULL) {
    if (WhyOut != NULL) {
      *WhyOut = "system memory source without a walk or a buffer";
    }
    return FALSE;
  }
  while (Done < Bytes) {
    ULONG64         Cur = Va + Done;
    ULONG64         PageOff = Cur & (RKG_DISP_BLT_PAGE_SIZE - 1);
    ULONG           Chunk = (ULONG)(RKG_DISP_BLT_PAGE_SIZE - PageOff);
    ULONG64         Pa;
    MM_COPY_ADDRESS Src;
    SIZE_T          Got = 0;

    if ((ULONG64)Chunk > Bytes - Done) {
      Chunk = (ULONG)(Bytes - Done);
    }
    if (WhyOut != NULL) {
      *WhyOut = "system memory page not mapped";       // 走表读不出这一页（PTE 无效、大页，或表页不在 RAM 里）
    }
    if (!RkgDispBltVirtToPa(W, Cur, &Pa)) {
      return FALSE;
    }
    if ((Pa & (RKG_DISP_BLT_PAGE_SIZE - 1)) != PageOff) {
      if (WhyOut != NULL) {
        *WhyOut = "system memory page is not page aligned";
      }
      return FALSE;
    }
    if (Pa >= MCUPT_OA_LIMIT) {
      if (WhyOut != NULL) {
        *WhyOut = "system memory page is above the GPU address limit";
      }
      return FALSE;
    }
    if (!RkgDispBltPaIsRam(W->Ram, Pa, Chunk)) {
      if (WhyOut != NULL) {
        *WhyOut = "system memory page is not in the managed physical memory";
      }
      return FALSE;
    }
    RtlZeroMemory(&Src, sizeof(Src));
    Src.PhysicalAddress.QuadPart = (LONGLONG)Pa;
    // 读回来的字节不足（页不在内存里、地址落在块外）：按失败处理 —— 这一行不写、之后的行也不写，已写的行不回滚
    // （同 bstor.c 的先例）。
    if (!NT_SUCCESS(MmCopyMemory((PUCHAR)Buf + Done, Src, (SIZE_T)Chunk, MM_COPY_MEMORY_PHYSICAL, &Got)) || Got != (SIZE_T)Chunk) {
      if (WhyOut != NULL) {
        *WhyOut = "the physical copy came back short";
      }
      return FALSE;
    }
    Done += Chunk;
  }
  if (WhyOut != NULL) {
    *WhyOut = "ok";
  }
  return TRUE;
}

// [Va, Va+Len) 的页布局：页对齐起点、首字节偏移、页数。IoAllocateMdl 的长度是 ULONG，限制在 4 GiB 以内。
static BOOLEAN
RkgDispBltPageRun (_In_ ULONG64 Va, _In_ ULONG64 Len, _Out_ ULONG64 *First, _Out_ ULONG *Offset,
                   _Out_ ULONG *Pages)
{
  ULONG64 Start;
  ULONG64 Total;

  *First = 0;
  *Offset = 0;
  *Pages = 0;
  if (Len == 0 || Va > (ULONG64)-1 - Len) {
    return FALSE;
  }
  Start = Va & ~(RKG_DISP_BLT_PAGE_SIZE - 1);
  Total = Len + (Va - Start);
  if (Total > 0xFFFFF000ull) {                         // 页数 × 4 KiB 装不进 ULONG
    return FALSE;
  }
  *First = Start;
  *Offset = (ULONG)(Va - Start);
  *Pages = (ULONG)((Total + RKG_DISP_BLT_PAGE_SIZE - 1) >> 12);
  return (BOOLEAN)(*Pages != 0);
}

// 映射建好之后复核：把这一段页重新走一遍页表，与填进 MDL 的那一份比。页不是本驱动锁住的，VidMm 在核对与映射
// 之间可以回收它；换走了就说明这个映射指向的不是这次呈现的页，写下去会落到别人的页上。走表带叶表缓存（同一 2 MiB
// 区的连续页只读一次表页），复核之前先清掉，否则比的是同一份缓存、什么也比不出来 —— 代价是每个 2 MiB 区多读一次叶表。
// 返回走表读不出或已经换走的页数。PASSIVE（MmCopyMemory 读表页）。
static ULONG
RkgDispBltSysMapVerify (_Inout_ RKG_DISP_BLT_WALK *W, _In_ ULONG64 First, _In_ ULONG Pages, _In_ const PPFN_NUMBER Pfn)
{
  ULONG64 PagePa;
  ULONG   i;
  ULONG   Moved = 0;

  W->Leaf = 0;
  for (i = 0; i < Pages; i++) {
    if (!RkgDispBltVirtToPa(W, First + (ULONG64)i * RKG_DISP_BLT_PAGE_SIZE, &PagePa) ||
        !RkgDispCalcBltSysMapPageMoved((ULONG64)Pfn[i] << PAGE_SHIFT, PagePa, RKG_DISP_BLT_PAGE_SIZE)) {
      Moved++;
    }
  }
  return Moved;
}

// 拆掉系统内存一侧的映射并释放 MDL：先解除映射，再清掉借来的 MDL_PAGES_LOCKED，最后释放 MDL。
// 清标志是这一步的一部分：页从来没被本驱动锁过，MDL 带着 MDL_PAGES_LOCKED 出去就会被当成"页还锁着"
// （kshim 的 IoFreeMdl 与系统的 Driver Verifier 都这样看）。Mdl 为空时什么也不做。
static VOID
RkgDispBltSysUnmap (_In_opt_ PVOID Base, _In_opt_ PMDL Mdl)
{
  if (Mdl == NULL) {
    return;
  }
  if (Base != NULL) {
    MmUnmapLockedPages(Base, Mdl);
  }
  Mdl->MdlFlags &= ~MDL_PAGES_LOCKED;
  IoFreeMdl(Mdl);
}

// 自留区建一次：第一次执行时开（PASSIVE），之后只有 PgOwn 的查表。目的侧走不走得成看它，建不起来就一直是回退这一支。
// 只试一次（Dev->PgOwnTried）：池不足或大块拿不到时不必每次呈现都再试一遍。
static VOID
RkgDispBltOwnEnsure (_In_ PGPU_DEVICE Dev)
{
  if (Dev == NULL || Dev->PgOwn != NULL || KeGetCurrentIrql() != PASSIVE_LEVEL) {
    return;
  }
  if (InterlockedCompareExchange(&Dev->PgOwnTried, 1, 0) != 0) {
    return;
  }
  (VOID)RkgPgOwnOpen(Dev, RKG_DISP_BLT_OWN_BYTES);
}

// 目的整段 [Va, Va+Len) 都在自留区里时回数据起点的内核可写地址：逐页走表取物理地址，按块内映射换算，要求块内地址连续
// （写的时候按基址 + 偏移一行行走）。不建 MDL、不借标志。不满足时回 NULL 并把原因写进 *WhyOut —— 调用方据此退回自建
// MDL 的那条路（目的页归 VidMm），原因进第一次的 'W' 行。PASSIVE（走表是 MmCopyMemory）。
static PVOID
RkgDispBltMapOwn (_In_opt_ PGPU_DEVICE Dev, _Inout_ RKG_DISP_BLT_WALK *W, _In_ ULONG64 Va, _In_ ULONG64 Len,
                  _Out_ PCSTR *WhyOut)
{
  ULONG64 First = 0;
  ULONG64 Base = 0;
  ULONG64 Prev = 0;
  ULONG   Offset = 0;
  ULONG   Pages = 0;
  ULONG   i;

  *WhyOut = "the destination is not in the driver-managed block";
  if (Dev == NULL || W == NULL || RkgPgOwnBytes(Dev) == 0ull || !RkgDispBltPageRun(Va, Len, &First, &Offset, &Pages)) {
    return NULL;
  }
  for (i = 0; i < Pages; i++) {
    ULONG64 PagePa = 0;
    PVOID   Map;

    if (!RkgDispBltVirtToPa(W, First + (ULONG64)i * RKG_DISP_BLT_PAGE_SIZE, &PagePa)) {
      *WhyOut = "system memory page not mapped";
      return NULL;
    }
    Map = RkgPgOwnMap(Dev, PagePa, 1u);
    if (Map == NULL) {
      return NULL;                                   // 原因保持"不是自留区的页"：这一页归 VidMm
    }
    if (i == 0) {
      Base = (ULONG64)Map;
    } else if ((ULONG64)Map != Prev + RKG_DISP_BLT_PAGE_SIZE) {
      *WhyOut = "the driver-managed pages of the destination are not consecutive";
      return NULL;
    }
    Prev = (ULONG64)Map;
  }
  *WhyOut = "driver-managed block";
  return (PVOID)(Base + Offset);
}

// 系统内存一侧要写的那一段 [Va, Va+Len)（目的）：逐页按分页进程页表换成 PFN，填进一个已锁定的 MDL，再映射到系统空间。
// 源不从这里走：源按物理地址读（RkgDispBltReadVa），不建 MDL。
// 不能用 MmGetVirtualForPhysical：ARM64 上它按 PFN 记录的 PteAddress 反算 VA，页只映射在用户进程里时
// 得到的是那个进程的用户态地址，系统线程里写它就是 0x1A/0x4477（蓝屏）。MDL 的系统空间映射在
// 哪个进程上下文都有效。
// 页不是本驱动锁住的（见文件头）：映射照建，但建好之后立刻重走一遍页表核对（RkgDispBltSysMapVerify），
// 有页已经换走就拆映射、按独立原因失败 —— 那种情况下写下去的是不属于这次呈现的页。
// 成功：返回数据起点（= 映射基址 + Run 偏移），*BaseOut 与 *MdlOut 交给 RkgDispBltSysUnmap；
// 失败返回 NULL、*Why 给原因，不留映射。
static PVOID
RkgDispBltMapSys (_In_opt_ PGPU_DEVICE Dev, _Inout_ RKG_DISP_BLT_WALK *W, _In_ ULONG64 Va, _In_ ULONG64 Len,
                  _Out_ PVOID *BaseOut, _Out_ PMDL *MdlOut, _Out_ PCSTR *Why)
{
  PMDL        Mdl;
  PPFN_NUMBER Pfn;
  ULONG64     First;
  ULONG64     PagePa;
  ULONG       Offset;
  ULONG       Pages;
  ULONG       Moved;
  ULONG       i;
  PVOID       Mapped;
  PVOID       Own;
  PCSTR       OwnWhy = "ok";
  LONG        Nth;

  *BaseOut = NULL;
  *MdlOut = NULL;
  *Why = "system memory side";
  // 目的页归本驱动所有（自留区）：按块内的那份映射写，不建 MDL、不自置也不借 MDL_PAGES_LOCKED。
  Own = RkgDispBltMapOwn(Dev, W, Va, Len, &OwnWhy);
  if (Own != NULL) {
    if (InterlockedCompareExchange(&RkgDispBltOwnUsed, 1, 0) == 0) {
      GpuLog('I', "disp.blt: the destination of the system memory side is written in the driver-managed block at GPU va "
             "%llx (block %llu bytes): one mapping built once per device, no MDL per operation and no borrowed "
             "MDL_PAGES_LOCKED, so Driver Verifier has nothing to report on this side",
             Va, (Dev != NULL) ? RkgPgOwnBytes(Dev) : 0ull);
    }
    *Why = OwnWhy;
    return Own;
  }
  if (InterlockedCompareExchange(&RkgDispBltOwnMissed, 1, 0) == 0) {
    GpuLog('I', "disp.blt: the destination is not in the driver-managed block (%s), so the write falls back to an MDL "
           "built here; that mapping borrows MDL_PAGES_LOCKED and is what Driver Verifier reports as 0xC4/0x85 "
           "(docs/display/present/blt-present/design.md)", OwnWhy);
  }
  if (InterlockedCompareExchange(&RkgDispBltSysMapWarned, 1, 0) == 0) {
    GpuLog('W', "disp.blt: the source of the system memory side is read by physical address (MmCopyMemory, no MDL); the "
           "destination is written through a mapping with a borrowed MDL_PAGES_LOCKED because this driver has no lockable "
           "address for VidMm's pages, so Driver Verifier reports 0xC4/0x85 on the write side only "
           "(docs/display/present/blt-present/design.md); each mapping is re-walked after it is built and dropped when a page moved");
  }
  if (!RkgDispBltPageRun(Va, Len, &First, &Offset, &Pages)) {
    *Why = "system memory range out of bounds";
    return NULL;
  }
  Mdl = IoAllocateMdl(NULL, Pages << 12, FALSE, FALSE, NULL);
  if (Mdl == NULL) {
    *Why = "no MDL for the system memory side";
    return NULL;
  }
  // IoAllocateMdl 已初始化 MDL 头；不再 MmInitializeMdl：它把 MdlFlags 清零，冲掉 IoAllocateMdl 设的分配类标志
  // （MDL_ALLOCATED_FIXED_SIZE），IoFreeMdl 就把它还错地方 [SDK: km/wdm.h 的 MmInitializeMdl]
  Pfn = MmGetMdlPfnArray(Mdl);
  for (i = 0; i < Pages; i++) {
    ULONG Verdict;

    *Why = "system memory page not mapped";              // 走表读不出这一页（PTE 无效、大页，或表页不在 RAM 里）
    if (!RkgDispBltVirtToPa(W, First + (ULONG64)i * RKG_DISP_BLT_PAGE_SIZE, &PagePa)) {
      RkgDispBltSysUnmap(NULL, Mdl);
      return NULL;
    }
    Verdict = RkgDispCalcBltSysMapPage(PagePa, RKG_DISP_BLT_PAGE_SIZE, MCUPT_OA_LIMIT,
                                       (ULONG)RkgDispBltPaIsRam(W->Ram, PagePa, RKG_DISP_BLT_PAGE_SIZE));
    if (Verdict != RKG_DISP_BLT_SYSMAP_OK) {
      *Why = (Verdict == RKG_DISP_BLT_SYSMAP_UNALIGNED) ? "system memory page is not page aligned" :
             ((Verdict == RKG_DISP_BLT_SYSMAP_ABOVE_OA) ? "system memory page is above the GPU address limit" :
              "system memory page is not in the managed physical memory");
      RkgDispBltSysUnmap(NULL, Mdl);
      return NULL;
    }
    Pfn[i] = (PFN_NUMBER)(PagePa >> PAGE_SHIFT);
  }
  // 借来的标志：这些页属于 VidMm，不是本驱动锁住的（来历与残余风险见文件头）。只在这一次映射的范围内借：
  // 填 PFN 之前不置（那时还可能失败退出），拆映射时清掉（RkgDispBltSysUnmap）。
  Mdl->MdlFlags |= MDL_PAGES_LOCKED;
  Mapped = MmGetSystemAddressForMdlSafe(Mdl, NormalPagePriority | MdlMappingNoExecute);
  if (Mapped == NULL) {
    *Why = "no system VA for the system memory side";
    RkgDispBltSysUnmap(NULL, Mdl);
    return NULL;
  }
  Moved = RkgDispBltSysMapVerify(W, First, Pages, Pfn);
  if (Moved != 0) {
    RkgDispBltSysUnmap(Mapped, Mdl);
    LONG64 Total = InterlockedAdd64(&RkgDispBltSysMapMovedPages, (LONG64)Moved);

    Nth = InterlockedIncrement(&RkgDispBltSysMapMovedSeq);
    GpuLog((Nth <= (LONG)RKG_DISP_BLT_LOG_FIRST) ? 'W' : 'D', "disp.blt: system memory side at GPU va %llx: %lu of %lu page(s) "
           "moved between the page-table walk and the mapping: the mapping is dropped and nothing is written (n=%ld, %lld page(s) "
           "moved so far)", Va, Moved, Pages, Nth, Total);
    *Why = "system memory pages moved before the mapping was built";
    return NULL;
  }
  *BaseOut = Mapped;
  *MdlOut = Mdl;
  return (PVOID)((PUCHAR)Mapped + Offset);
}

// ---- 布局探测 -------------------------------------------------------------------------------------------------------

// 每种呈现（Blt、ColorFill、其它）第一次到达时记一行系统给的 NumSrcAllocations/NumDstAllocations：它们是上下文
// 分配的个数，只作日志对照（应用的位块呈现上是 0），不是拒绝依据，实测值要能在日志里看到。PASSIVE（DxgkDdiPresent）。
static VOID
RkgDispBltCountsNote (_In_ const DXGKARG_PRESENT *P)
{
  ULONG Kind = (P->Flags.Blt != 0) ? 0u : ((P->Flags.ColorFill != 0) ? 1u : 2u);

  if (InterlockedCompareExchange(&RkgDispBltCountsSeen[Kind], 1, 0) == 0) {
    GpuLog('I', "disp.blt: first %s present: NumSrcAllocations %u NumDstAllocations %u (flags 0x%x)",
           (Kind == 0u) ? "blt" : ((Kind == 1u) ? "colorfill" : "other"), P->NumSrcAllocations, P->NumDstAllocations,
           P->Flags.Value);
  }
}

// 分配记录里的段：优先用最近一次驻留通知的段，没有通知过就用创建时定的段。
// 标准分配 #1（主表面）是 2，#2（影子表面）是 1（开发板实测）。
static ULONG
RkgDispBltAllocSeg (_In_ const RKG_DISP_BLT_ALLOC *A)
{
  return (A->ResSeg != 0) ? A->ResSeg : A->PreferredSeg;
}

// 取这次呈现的源与目的分配。联合体按 pAllocationInfo（DXGK_PRESENTALLOCATIONINFO[]）解释：本驱动是 WDDM 2.x 的
// GPU 虚拟地址模式，Blt/ColorFill 路径上系统给的是它 [SDK: shared/d3dkmddi.h 的 DXGK_PRESENTALLOCATIONINFO]，开发板实测同样是它（两个
// 打开句柄都能经 RkgAllocQueryOpen 认出）。联合体取哪一员由接口决定，不按内容猜；pAllocationList 不再试读。
// 读哪几项只按标志决定（RkgDispCalcBltItems）：目的在 DXGK_PRESENT_DESTINATION_INDEX；源在 DXGK_PRESENT_SOURCE_INDEX，
// 只有 Blt 读，ColorFill 一项都不读。项数 NumSrcAllocations/NumDstAllocations 是上下文分配的个数，系统对应用的
// 位块呈现填 0，不作为拒绝依据（依据见 docs/display/present/blt-present/reference.md）。
// 返回 FALSE 时 *WhyOut 写原因（对象与字段），调用方记日志。
static BOOLEAN
RkgDispBltProbeLayout (_In_ PGPU_DEVICE Dev, _In_ const DXGKARG_PRESENT *P, _Out_ RKG_DISP_BLT_PROBE *Probe,
                       _Out_opt_ PCSTR *WhyOut)
{
  const DXGK_PRESENTALLOCATIONINFO *Info;
  RKG_DISP_BLT_ALLOC                SrcInfo;
  RKG_DISP_BLT_ALLOC                DstInfo;
  uint32_t                          Items;
  PCSTR                             Why;

  RtlZeroMemory(Probe, sizeof(*Probe));
  Why = "missing present arguments";
  if (Dev == NULL || P == NULL || P->pAllocationInfo == NULL) {
    goto Fail;
  }
  RkgDispBltCountsNote(P);
  Items = RkgDispCalcBltItems(P->Flags.Blt, P->NumSrcAllocations, P->NumDstAllocations);
  RtlZeroMemory(&SrcInfo, sizeof(SrcInfo));
  RtlZeroMemory(&DstInfo, sizeof(DstInfo));
  Info = P->pAllocationInfo;
  // 先记下要读的那几项的句柄：句柄认不出时 Layout 留 NONE，调用方的诊断行仍从这里取句柄的原值，
  // 不再另读 pAllocationInfo（本函数是 pAllocationInfo 唯一的读者）。
  Probe->DstHandle = Info[DXGK_PRESENT_DESTINATION_INDEX].hDeviceSpecificAllocation;
  if ((Items & RKG_DISP_BLT_ITEMS_SRC) != 0u) {
    Probe->SrcHandle = Info[DXGK_PRESENT_SOURCE_INDEX].hDeviceSpecificAllocation;
  }
  if (RkgAllocQueryOpen(Info[DXGK_PRESENT_DESTINATION_INDEX].hDeviceSpecificAllocation, Dev, &DstInfo) != STATUS_SUCCESS) {
    Why = "pAllocationInfo destination handle is not an open allocation of this device";
    goto Fail;
  }
  if ((Items & RKG_DISP_BLT_ITEMS_SRC) != 0u &&
      RkgAllocQueryOpen(Info[DXGK_PRESENT_SOURCE_INDEX].hDeviceSpecificAllocation, Dev, &SrcInfo) != STATUS_SUCCESS) {
    Why = "pAllocationInfo source handle is not an open allocation of this device";
    goto Fail;
  }
  Probe->Layout = RKG_DISP_BLT_LAYOUT_INFO;
  Probe->DstSeg = RkgDispBltAllocSeg(&DstInfo);
  Probe->DstSysSeg = Info[DXGK_PRESENT_DESTINATION_INDEX].SegmentId;
  Probe->DstVa = Info[DXGK_PRESENT_DESTINATION_INDEX].AllocationVirtualAddress;
  Probe->DstPa = (ULONG64)Info[DXGK_PRESENT_DESTINATION_INDEX].PhysicalAddress.QuadPart;
  if ((Items & RKG_DISP_BLT_ITEMS_SRC) != 0u) {
    Probe->SrcSeg = RkgDispBltAllocSeg(&SrcInfo);
    Probe->SrcSysSeg = Info[DXGK_PRESENT_SOURCE_INDEX].SegmentId;
    Probe->SrcVa = Info[DXGK_PRESENT_SOURCE_INDEX].AllocationVirtualAddress;
  }
  if (WhyOut != NULL) {
    *WhyOut = NULL;
  }
  return TRUE;

Fail:
  if (WhyOut != NULL) {
    *WhyOut = Why;
  }
  return FALSE;
}

BOOLEAN
RkgDispBltProbe (_In_ PGPU_DEVICE Dev, _In_ const DXGKARG_PRESENT *P, _Out_ RKG_DISP_BLT_PROBE *Probe)
{
  if (Probe == NULL) {
    return FALSE;
  }
  return RkgDispBltProbeLayout(Dev, P, Probe, NULL);
}

// ---- Present：校验与记录 --------------------------------------------------------------------------------------------

// 标准分配的表面描述是否可用于本模块：布局是线性、宽高非 0、行距装得下一行且按 4 字节对齐、格式是 32 位 RGB。
// 布局与格式是能力不支持（NOT_SUPPORTED），几何与行距是参数不合格（INVALID_PARAMETER）。
// 布局排第一：AFBC 表面的 Pitch 不是线性行距，先核几何会把它误报成参数不合格。
static BOOLEAN
RkgDispBltSurfaceOk (_In_ const RKG_DISP_BLT_ALLOC *A, _Out_ PCSTR *Why, _Out_ NTSTATUS *St)
{
  *St = STATUS_NOT_SUPPORTED;
  if (RkgDispCalcBltLayoutOk(A->Layout) != RKG_DISP_PBLT_OK) {
    *Why = "surface layout not linear (only linear)";
    return FALSE;
  }
  if (A->Width == 0 || A->Height == 0 || A->Pitch == 0 || A->Width > 0x7FFFFFFFu || A->Height > 0x7FFFFFFFu) {
    *Why = "surface geometry";
    *St = STATUS_INVALID_PARAMETER;
    return FALSE;
  }
  if ((A->Pitch & 3u) != 0 || (ULONG64)A->Pitch < (ULONG64)A->Width * 4u) {
    *Why = "surface pitch";
    *St = STATUS_INVALID_PARAMETER;
    return FALSE;
  }
  if (A->Format != D3DDDIFMT_A8R8G8B8 && A->Format != D3DDDIFMT_X8R8G8B8) {
    *Why = "surface format (only 32-bit RGB)";
    return FALSE;
  }
  return TRUE;
}

static NTSTATUS
RkgDispBltReject (_Out_ PCSTR *Why, _In_z_ PCSTR Text, _In_ NTSTATUS St)
{
  *Why = Text;
  return St;
}

// 两个矩形是否有共同像素（半开区间；空矩形不算重叠）。NoOverlapScreenBlt = 1 的能力声明要求同表面重叠的
// Blt 由 dxgkrnl 挡掉；这里再挡一次，保证 DDI 与 PresentationCaps 一致。
static BOOLEAN
RkgDispBltRectsOverlap (_In_ const RECT *A, _In_ const RECT *B)
{
  LONG L = (A->left > B->left) ? A->left : B->left;
  LONG T = (A->top > B->top) ? A->top : B->top;
  LONG R = (A->right < B->right) ? A->right : B->right;
  LONG Bo = (A->bottom < B->bottom) ? A->bottom : B->bottom;

  return (BOOLEAN)(L < R && T < Bo);
}

// 源与目的矩形尺寸不等就是拉伸；本模块不做拉伸，与“不支持的标志”一样回 NOT_SUPPORTED。
static BOOLEAN
RkgDispBltRectsStretch (_In_ const RKG_DISP_BLT_RECT *Src, _In_ const RKG_DISP_BLT_RECT *Dst)
{
  return (BOOLEAN)(((INT64)Src->right - Src->left) != ((INT64)Dst->right - Dst->left) ||
                   ((INT64)Src->bottom - Src->top) != ((INT64)Dst->bottom - Dst->top));
}

NTSTATUS
RkgDispBltPresent (_In_ PGPU_DEVICE Dev, _In_opt_ HANDLE hKmdProcess, _In_ const VOID *Owner, _Inout_ DXGKARG_PRESENT *P,
                   _Out_ PCSTR *Why)
{
  RKG_DISP_BLT_PROBE Probe;
  RKG_DISP_BLT_ALLOC     SrcAlloc;
  RKG_DISP_BLT_ALLOC     DstAlloc;
  RKG_DISP_BLT_REC   Local;                          // 记录先写在栈上：登记与拷进私有数据用的是同一份
  RKG_DISP_BLT_REC  *Rec = &Local;
  RKG_DISP_BLT_DMA_CMD Cmd;
  RKG_DISP_BLT_OP    Op;
  RKG_DISP_BLT_RECT  Clip;
  RKG_DISP_BLT_RECT  Sub;
  NTSTATUS           SurfaceSt;
  ULONG              i;
  ULONG              Count;
  LONG               Seq;

  *Why = "no blt/colorfill";
  if (Dev == NULL || hKmdProcess == NULL || P == NULL) {
    return RkgDispBltReject(Why, "missing present arguments", STATUS_INVALID_PARAMETER);
  }
  if (P->pDmaBufferPrivateData == NULL || P->DmaBufferPrivateDataSize < sizeof(*Rec)) {
    return RkgDispBltReject(Why, "private data too small", STATUS_INVALID_PARAMETER);
  }
  if (P->MultipassOffset != 0) {
    return RkgDispBltReject(Why, "multipass present", STATUS_NOT_SUPPORTED);
  }

  // 只支持 Blt 或 ColorFill 之一；色键、旋转、LinearToSrgb、立体、MPO、保留位一律不支持；矩形尺寸不等按拉伸拒绝。
  if (P->Flags.Blt && P->Flags.ColorFill) {
    return RkgDispBltReject(Why, "blt and colorfill together", STATUS_NOT_SUPPORTED);
  }
  if ((P->Flags.Value & ~(0x3u | 0x800u)) != 0) {        // Blt 0x1 / ColorFill 0x2；0x800 是 BltStereoUseRight
    return RkgDispBltReject(Why, "unsupported present flags", STATUS_NOT_SUPPORTED);
  }
  if (P->Flags.BltStereoUseRight != 0 && P->Flags.Blt == 0) {
    return RkgDispBltReject(Why, "stereo use-right without blt", STATUS_NOT_SUPPORTED);
  }

  if (!RkgDispBltProbeLayout(Dev, P, &Probe, Why)) {
    return STATUS_INVALID_PARAMETER;                 // *Why 已写出对象与字段
  }
  // 系统给的 SegmentId 与分配记录里的段分开打：开发板实测系统值是 0，校验与记录都用分配记录。
  Seq = InterlockedIncrement(&RkgDispBltPresentSeq);
  if (Seq <= (LONG)RKG_DISP_BLT_SEG_LOG_FIRST || (Seq % RKG_DISP_BLT_SEG_LOG_EVERY) == 0) {
    GpuLog('I', "disp.blt: present #%ld layout %u seg src rec %u sys %u dst rec %u sys %u", Seq, Probe.Layout,
           Probe.SrcSeg, Probe.SrcSysSeg, Probe.DstSeg, Probe.DstSysSeg);
  }
  if (RkgAllocQueryOpen(Probe.DstHandle, Dev, &DstAlloc) != STATUS_SUCCESS) {
    return RkgDispBltReject(Why, "destination allocation", STATUS_INVALID_PARAMETER);
  }
  // 与上一行同一采样：写出目的分配的驻留段、段内地址与换算出的物理地址，并与两个源当前扫描的地址比对。
  // 用途是判明位块传输写进的表面是不是正在扫描输出的那一块：不是时，屏幕上看不到这次呈现的内容。
  // 只读分配记录与扫描记录，不改任何状态。目的不在光圈段或换算失败时物理地址记 0。
  if (Seq <= (LONG)RKG_DISP_BLT_SEG_LOG_FIRST || (Seq % RKG_DISP_BLT_SEG_LOG_EVERY) == 0) {
    uint64_t DstScanPa = 0;
    uint32_t DstForm = 0;
    ULONG64  Scan0 = 0;
    ULONG64  Scan1 = 0;

    if (DstAlloc.ResSeg == RKG_SEG_APERTURE) {
      DstScanPa = DstAlloc.ResAddr;              // 光圈内：段地址就是 IOVA，没有物理地址可换算
      DstForm = RKG_SEG_FORM_BASE;
    }
    if (Dev->Disp != NULL) {
      Scan0 = (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Dev->Disp->Src[0].ScanPa, 0, 0);
      Scan1 = (ULONG64)InterlockedCompareExchange64((volatile LONG64 *)&Dev->Disp->Src[1].ScanPa, 0, 0);
    }
    GpuLog('I', "disp.blt: present #%ld destination %lux%lu pitch %lu fmt %lu std %lu resident seg %lu addr %016llx "
           "pa %016llx (system pa %016llx); source 0 scans %016llx, source 1 scans %016llx: destination %s",
           Seq, DstAlloc.Width, DstAlloc.Height, DstAlloc.Pitch, DstAlloc.Format, DstAlloc.StdType, DstAlloc.ResSeg,
           DstAlloc.ResAddr, (ULONG64)DstScanPa, Probe.DstPa, Scan0, Scan1,
           (DstScanPa != 0 && (DstScanPa == Scan0 || DstScanPa == Scan1)) ? "is scanned out"
                                                                         : "is not the scanned surface");
  }
  if (!RkgDispBltSurfaceOk(&DstAlloc, Why, &SurfaceSt)) {
    return RkgDispBltReject(Why, *Why, SurfaceSt);
  }
  if (Probe.DstSeg != RKG_SEG_APERTURE) {
    return RkgDispBltReject(Why, "destination segment", STATUS_INVALID_PARAMETER);
  }
  if (Probe.DstVa == 0) {
    return RkgDispBltReject(Why, "destination GPU VA", STATUS_INVALID_PARAMETER);
  }

  RtlZeroMemory(&SrcAlloc, sizeof(SrcAlloc));
  if (P->Flags.Blt) {
    if (RkgAllocQueryOpen(Probe.SrcHandle, Dev, &SrcAlloc) != STATUS_SUCCESS) {
      return RkgDispBltReject(Why, "source allocation", STATUS_INVALID_PARAMETER);
    }
    if (!RkgDispBltSurfaceOk(&SrcAlloc, Why, &SurfaceSt)) {
      return RkgDispBltReject(Why, *Why, SurfaceSt);
    }
    if (Probe.SrcSeg != RKG_SEG_APERTURE) {
      return RkgDispBltReject(Why, "source segment", STATUS_INVALID_PARAMETER);
    }
    if (Probe.SrcVa == 0) {
      return RkgDispBltReject(Why, "source GPU VA", STATUS_INVALID_PARAMETER);
    }
    // qai.c 的 PresentationCaps 是 NoScreenToScreenBlt = 1、NoOverlapScreenBlt = 1：同表面重叠的 Blt 回 NOT_SUPPORTED，与能力声明一致。
    // 这里用的是分配记录里的段（Probe.SrcSeg/DstSeg），不是系统给的 SegmentId。
    if (Probe.SrcHandle == Probe.DstHandle && RkgDispBltRectsOverlap(&P->SrcRect, &P->DstRect)) {
      return RkgDispBltReject(Why, "overlapping blt", STATUS_NOT_SUPPORTED);
    }
  }

  // 子矩形：SubRectCnt = 0 时用整块 SrcRect/DstRect；否则 pDstSubRects 给的是目的表面上的绝对坐标，
  // 源坐标按 SrcRect + (子矩形 - DstRect) 平移（不拉伸）[SDK: d3dkmddi.h 的 DXGK_PRESENTALLOCATIONINFO]。越界按 INVALID_PARAMETER 拒绝。
  Count = (P->SubRectCnt != 0) ? P->SubRectCnt : 1u;
  if (P->SubRectCnt != 0 && P->pDstSubRects == NULL) {
    return RkgDispBltReject(Why, "subrect list missing", STATUS_INVALID_PARAMETER);
  }
  if (Count > RKG_DISP_BLT_OPS_MAX) {
    return RkgDispBltReject(Why, "too many subrects", STATUS_NOT_SUPPORTED);
  }

  // 私有数据先清零：中途拒绝时这里不能留下有效记录。记录在栈上写完、核完，最后整条拷进私有数据并登记。
  RtlZeroMemory(P->pDmaBufferPrivateData, sizeof(*Rec));
  RtlZeroMemory(Rec, sizeof(*Rec));
  Rec->Kind = P->Flags.Blt ? RKG_DISP_BLT_KIND_BLT : RKG_DISP_BLT_KIND_FILL;
  Rec->Bpp = RKG_DISP_BLT_BPP;
  Rec->Layout = Probe.Layout;
  Rec->SrcSeg = Probe.SrcSeg;
  Rec->DstSeg = Probe.DstSeg;
  Rec->SrcSysSeg = Probe.SrcSysSeg;
  Rec->DstSysSeg = Probe.DstSysSeg;
  Rec->SrcWidth = SrcAlloc.Width;
  Rec->SrcHeight = SrcAlloc.Height;
  Rec->DstWidth = DstAlloc.Width;
  Rec->DstHeight = DstAlloc.Height;
  Rec->SrcPitch = SrcAlloc.Pitch;
  Rec->DstPitch = DstAlloc.Pitch;
  // 立体分配的左视图在分配起点，右视图在 RightOffset；UseRight 只改源起点，矩形仍按一个视图的宽高核。
  Rec->SrcVa = Probe.SrcVa + ((P->Flags.BltStereoUseRight != 0 && SrcAlloc.Stereo != 0) ? SrcAlloc.RightOffset : 0u);
  Rec->DstVa = Probe.DstVa;
  Rec->DstPa = Probe.DstPa;
  Rec->hKmdProcess = (ULONG64)(ULONG_PTR)hKmdProcess;

  for (i = 0; i < Count; i++) {
    if (P->SubRectCnt != 0) {
      Sub = RkgDispBltRectOf(P->pDstSubRects)[i];
      if (Sub.left < P->DstRect.left || Sub.top < P->DstRect.top || Sub.right > P->DstRect.right ||
          Sub.bottom > P->DstRect.bottom || Sub.left >= Sub.right || Sub.top >= Sub.bottom) {
        return RkgDispBltReject(Why, "subrect outside DstRect", STATUS_INVALID_PARAMETER);
      }
      Op.Dst = Sub;
      if (P->Flags.Blt) {
        Op.Src.left = P->SrcRect.left + (Sub.left - P->DstRect.left);
        Op.Src.top = P->SrcRect.top + (Sub.top - P->DstRect.top);
        Op.Src.right = P->SrcRect.right + (Sub.right - P->DstRect.right);
        Op.Src.bottom = P->SrcRect.bottom + (Sub.bottom - P->DstRect.bottom);
        if (RkgDispBltRectsStretch(&Op.Src, &Op.Dst)) {
          return RkgDispBltReject(Why, "stretch blt", STATUS_NOT_SUPPORTED);
        }
        if (!RkgDispCalcBltRect(&Op.Src, &Op.Dst, SrcAlloc.Width, SrcAlloc.Height, DstAlloc.Width, DstAlloc.Height,
                                &Clip)) {
          return RkgDispBltReject(Why, "source/destination rectangle", STATUS_INVALID_PARAMETER);
        }
      } else {
        if (!RkgDispCalcBltRect(&Op.Dst, &Op.Dst, DstAlloc.Width, DstAlloc.Height, DstAlloc.Width, DstAlloc.Height,
                                &Clip)) {
          return RkgDispBltReject(Why, "destination rectangle", STATUS_INVALID_PARAMETER);
        }
        Op.Src.left = Op.Src.top = Op.Src.right = Op.Src.bottom = 0;
      }
    } else {
      Op.Src = *RkgDispBltRectOf(&P->SrcRect);
      Op.Dst = *RkgDispBltRectOf(&P->DstRect);
      if (P->Flags.Blt) {
        if (RkgDispBltRectsStretch(&Op.Src, &Op.Dst)) {
          return RkgDispBltReject(Why, "stretch blt", STATUS_NOT_SUPPORTED);
        }
        if (!RkgDispCalcBltRect(&Op.Src, &Op.Dst, SrcAlloc.Width, SrcAlloc.Height, DstAlloc.Width, DstAlloc.Height,
                                &Clip)) {
          return RkgDispBltReject(Why, "source/destination rectangle", STATUS_INVALID_PARAMETER);
        }
      } else {
        Op.Src.left = Op.Src.top = Op.Src.right = Op.Src.bottom = 0;
        if (!RkgDispCalcBltRect(&Op.Dst, &Op.Dst, DstAlloc.Width, DstAlloc.Height, DstAlloc.Width, DstAlloc.Height,
                                &Clip)) {
          return RkgDispBltReject(Why, "destination rectangle", STATUS_INVALID_PARAMETER);
        }
      }
    }
    if (!P->Flags.Blt) {
      Op.Color = P->Color;
    } else {
      Op.Color = 0;
    }
    Op.Reserved = 0;
    Rec->Ops[Rec->OpCount++] = Op;
  }

  // 系统在 DdiPresent 返回成功后核 pDmaBuffer 已前移、DMABufferLength > 0；只写私有数据会记 triage 9448/9497，
  // 之后的空提交 DmaBufferSize 也是 0（开发板实测）。空间不够时按 DDI
  // 约定返回 STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER，系统会换更大的缓冲重试；此时私有数据里还没有有效记录。
  if (P->pDmaBuffer == NULL) {
    return RkgDispBltReject(Why, "missing DMA buffer", STATUS_INVALID_PARAMETER);
  }
  if (P->DmaSize < (UINT)sizeof(Cmd)) {
    return RkgDispBltReject(Why, "insufficient DMA buffer", STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER);
  }
  Cmd.Magic = RKG_DISP_BLT_DMA_MAGIC;
  Cmd.Size = (ULONG)sizeof(Cmd);
  Cmd.Kind = Rec->Kind;
  Cmd.Reserved = 0;
  RtlCopyMemory(P->pDmaBuffer, &Cmd, sizeof(Cmd));
  P->pDmaBuffer = (PUCHAR)P->pDmaBuffer + sizeof(Cmd);
  Rec->Size = (ULONG)sizeof(*Rec);
  Rec->Magic = RKG_DISP_BLT_MAGIC;
  // 记录与 DMA 命令都写好后才拷进私有数据，提交路径这时才看得到它。登记用栈上这一份：GDI 执行端只执行与登记
  // 逐字节相同的记录（hwq_exec.c 的 RkgHwqExecGdiRecord），登记不能取私有数据里那份——那份写进去之后就不归驱动独占。
  RtlCopyMemory(P->pDmaBufferPrivateData, Rec, sizeof(*Rec));
  RkgGpuGdiRecRegister(Dev, Owner, Rec);
  *Why = "recorded";
  return STATUS_SUCCESS;
}

// ---- 执行：提交路径里用 CPU 做拷贝/填充 -----------------------------------------------------------------------------

static NTSTATUS
RkgDispBltExecFail (_Out_ PCSTR *Why, _In_z_ PCSTR Text)
{
  *Why = Text;
  return STATUS_INVALID_PARAMETER;
}

// 在矩形里按固定 8×8 网格数非零的 32 位像素。只读已经映射好的内存（源或目的），不另外映射。
// 宽高小于 8 时相邻抽样点重合成同一个像素，计数按点算。
static ULONG
RkgDispBltSampleRect (_In_reads_bytes_(Height * PitchBytes) const UCHAR *Base, _In_ ULONG PitchBytes, _In_ ULONG Width,
                      _In_ ULONG Height)
{
  ULONG NonZero = 0;
  ULONG gx;
  ULONG gy;

  if (Base == NULL || Width == 0 || Height == 0 || (ULONG64)PitchBytes < (ULONG64)Width * 4u) {
    return 0;
  }
  for (gy = 0; gy < RKG_DISP_BLT_SAMPLE_GRID; gy++) {
    const UCHAR *Row = Base + (SIZE_T)((ULONG64)gy * Height / RKG_DISP_BLT_SAMPLE_GRID) * PitchBytes;

    for (gx = 0; gx < RKG_DISP_BLT_SAMPLE_GRID; gx++) {
      ULONG x = (ULONG)((ULONG64)gx * Width / RKG_DISP_BLT_SAMPLE_GRID);
      ULONG Pixel;

      RtlCopyMemory(&Pixel, Row + (SIZE_T)x * 4u, sizeof(Pixel));
      if (Pixel != 0) {
        NonZero++;
      }
    }
  }
  return NonZero;
}

// 与 RkgDispBltSampleRect 同样的 8×8 网格，但源是按物理地址读的（不建映射）：每个抽样行读一行进 Buf 再数。
// 抽样只作日志，读不到就按 0 算，不影响拷贝本身（拷贝那一遍读不到才算失败）。Buf 至少 Width × 4 字节。
static ULONG
RkgDispBltSampleRectVa (_Inout_ RKG_DISP_BLT_WALK *W, _In_ ULONG64 Va, _In_ ULONG PitchBytes, _In_ ULONG Width,
                        _In_ ULONG Height, _In_ PVOID Buf, _In_ ULONG BufBytes)
{
  ULONG NonZero = 0;
  ULONG gx;
  ULONG gy;
  PCSTR Why = "ok";

  if (Buf == NULL || Width == 0 || Height == 0 || (ULONG64)PitchBytes < (ULONG64)Width * 4u ||
      (ULONG64)BufBytes < (ULONG64)Width * 4u) {
    return 0;
  }
  for (gy = 0; gy < RKG_DISP_BLT_SAMPLE_GRID; gy++) {
    ULONG64 Row = Va + (ULONG64)((ULONG64)gy * Height / RKG_DISP_BLT_SAMPLE_GRID) * PitchBytes;

    if (!RkgDispBltReadVa(W, Row, (ULONG64)Width * 4u, Buf, &Why)) {
      return 0;
    }
    for (gx = 0; gx < RKG_DISP_BLT_SAMPLE_GRID; gx++) {
      ULONG x = (ULONG)((ULONG64)gx * Width / RKG_DISP_BLT_SAMPLE_GRID);
      ULONG Pixel;

      RtlCopyMemory(&Pixel, (PUCHAR)Buf + (SIZE_T)x * 4u, sizeof(Pixel));
      if (Pixel != 0) {
        NonZero++;
      }
    }
  }
  return NonZero;
}

// 只执行已认领的拷贝：Rec 是调用方从私有数据拷到栈上、与登记逐字节核对过的那一份，不是私有数据本身。
NTSTATUS
RkgDispBltExecute (_In_ PGPU_DEVICE Dev, _In_ ULONG Fence, _In_ const RKG_DISP_BLT_REC *Rec)
{
  RKG_DISP_BLT_WALK *W;
  PHYSICAL_MEMORY_RANGE *Ram;
  RKG_PT_QUERY       Q;
  NTSTATUS           St;
  NTSTATUS           Result = STATUS_SUCCESS;
  RKG_DISP_BLT_RECT  Clip;
  PCSTR              Why = "ok";
  ULONG64            Bytes = 0;
  ULONG              Done = 0;
  ULONG              SrcSample = 0;                       // 第一个 op：拷贝前源矩形的非零抽样数
  ULONG              DstSample = 0;                       // 第一个 op：拷贝/填充后目的矩形的非零抽样数
  ULONG              i;
  LONG               Seq;

  if (Dev == NULL || Rec == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  if (Rec->Magic != RKG_DISP_BLT_MAGIC || Rec->Size != (ULONG)sizeof(*Rec) || Rec->Bpp != RKG_DISP_BLT_BPP ||
      (Rec->Kind != RKG_DISP_BLT_KIND_BLT && Rec->Kind != RKG_DISP_BLT_KIND_FILL) ||
      Rec->OpCount == 0 || Rec->OpCount > RKG_DISP_BLT_OPS_MAX) {
    return STATUS_INVALID_PARAMETER;
  }
  if (KeGetCurrentIrql() != PASSIVE_LEVEL) {
    return STATUS_INVALID_PARAMETER;
  }
  if ((Rec->DstPitch & 3u) != 0 || (ULONG64)Rec->DstPitch < (ULONG64)Rec->DstWidth * 4u ||
      (Rec->Kind == RKG_DISP_BLT_KIND_BLT &&
       ((Rec->SrcPitch & 3u) != 0 || (ULONG64)Rec->SrcPitch < (ULONG64)Rec->SrcWidth * 4u))) {
    return STATUS_INVALID_PARAMETER;
  }

  // 记录里的矩形是 Present 时已经核过的；执行前再核一次，防私有数据被改写后越界写主表面。
  for (i = 0; i < Rec->OpCount; i++) {
    const RKG_DISP_BLT_OP *Op = &Rec->Ops[i];

    if (Rec->Kind == RKG_DISP_BLT_KIND_BLT) {
      if (!RkgDispCalcBltRect(&Op->Src, &Op->Dst, Rec->SrcWidth, Rec->SrcHeight, Rec->DstWidth, Rec->DstHeight,
                              &Clip)) {
        return STATUS_INVALID_PARAMETER;
      }
    } else if (!RkgDispCalcBltRect(&Op->Dst, &Op->Dst, Rec->DstWidth, Rec->DstHeight, Rec->DstWidth, Rec->DstHeight,
                                   &Clip)) {
      return STATUS_INVALID_PARAMETER;
    }
  }

  St = RkgProcessQueryPt((HANDLE)(ULONG_PTR)Rec->hKmdProcess, 0, &Q);
  if (!NT_SUCCESS(St) || Q.RootPa == 0) {
    GpuLog('W', "disp.blt: fence %u exec: %s (0x%08x)", Fence, "no paging-process root page table", St);
    return STATUS_INVALID_PARAMETER;
  }
  // 目的侧的自留区在第一笔执行之前建一次（PASSIVE；建不起来就一直走回退那一支）。
  RkgDispBltOwnEnsure(Dev);
  Ram = MmGetPhysicalMemoryRanges();
  if (Ram == NULL) {
    GpuLog('W', "disp.blt: fence %u exec: no physical memory map", Fence);
    return STATUS_INVALID_PARAMETER;
  }
  W = (RKG_DISP_BLT_WALK *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*W), RKG_DISP_POOL_TAG);
  if (W == NULL) {
    ExFreePool(Ram);
    GpuLog('W', "disp.blt: fence %u exec: no memory for the page-table walk", Fence);
    return STATUS_INVALID_PARAMETER;
  }
  RtlZeroMemory(W, sizeof(*W));
  W->Root = Q.RootPa & MCUPT_PA_MASK;
  W->Ram = Ram;

  for (i = 0; i < Rec->OpCount; i++) {
    const RKG_DISP_BLT_OP *Op = &Rec->Ops[i];
    ULONG64 SrcStart = 0;
    ULONG64 DstStart;
    ULONG64 DstSpan;
    ULONG   WidthPx = (ULONG)(Op->Dst.right - Op->Dst.left);
    ULONG   Height = (ULONG)(Op->Dst.bottom - Op->Dst.top);
    ULONG   RowBytes = WidthPx * 4u;                    // 一行的字节数（源与目的都按它算）
    PVOID   Bounce = NULL;                              // 源行的中转缓冲（按物理地址读进来，不建映射）
    PVOID   DstPtr = NULL;
    PVOID   DstBase = NULL;
    PMDL    DstMdl = NULL;
    ULONG   y;

    if (Rec->Kind == RKG_DISP_BLT_KIND_BLT) {
      SrcStart = Rec->SrcVa + (ULONG64)Op->Src.top * Rec->SrcPitch + (ULONG64)Op->Src.left * 4u;
      Bounce = ExAllocatePool2(POOL_FLAG_NON_PAGED, RowBytes, RKG_DISP_POOL_TAG);
      if (Bounce == NULL) {
        Why = "no bounce buffer for the source rows";
        Result = RkgDispBltExecFail(&Why, Why);
        goto Done;
      }
    }

    DstStart = Rec->DstVa + (ULONG64)Op->Dst.top * Rec->DstPitch + (ULONG64)Op->Dst.left * 4u;
    DstSpan = (ULONG64)(Height - 1) * Rec->DstPitch + (ULONG64)WidthPx * 4u;
    DstPtr = RkgDispBltMapSys(Dev, W, DstStart, DstSpan, &DstBase, &DstMdl, &Why);
    if (DstPtr == NULL) {
      if (Bounce != NULL) {
        ExFreePoolWithTag(Bounce, RKG_DISP_POOL_TAG);
      }
      Result = RkgDispBltExecFail(&Why, Why);
      goto Done;
    }

    // 抽样只做第一个 op（日志里的 first 那组矩形）。源在拷贝前读，目的在拷贝/填充后读；
    // Linkr 全黑时用它分清是源本来就黑，还是写到了别处。
    if (Rec->Kind == RKG_DISP_BLT_KIND_BLT) {
      PUCHAR  D = (PUCHAR)DstPtr;
      ULONG64 Row = SrcStart;

      if (i == 0) {
        SrcSample = RkgDispBltSampleRectVa(W, SrcStart, Rec->SrcPitch, WidthPx, Height, Bounce, RowBytes);
      }
      // 源逐行按物理地址读（源的行之间不连续），读不全就判失败、不再写这一行之后的目的。
      for (y = 0; y < Height; y++) {
        if (!RkgDispBltReadVa(W, Row, (ULONG64)RowBytes, Bounce, &Why)) {
          RkgDispBltSysUnmap(DstBase, DstMdl);
          ExFreePoolWithTag(Bounce, RKG_DISP_POOL_TAG);
          Result = RkgDispBltExecFail(&Why, Why);
          goto Done;
        }
        RkgDispCalcBltRow((uint32_t *)D, (const uint32_t *)Bounce, WidthPx);
        Row += Rec->SrcPitch;
        D += Rec->DstPitch;
      }
    } else {
      RkgDispCalcFillRect((uint32_t *)DstPtr, Rec->DstPitch, WidthPx, Height, Op->Color);
    }
    if (i == 0) {
      KeMemoryBarrier();                                 // 目的可能是 WC 映射，读回前先让写入可见
      DstSample = RkgDispBltSampleRect((const UCHAR *)DstPtr, Rec->DstPitch, WidthPx, Height);
    }
    Bytes += (ULONG64)WidthPx * 4u * Height;
    Done++;

    RkgDispBltSysUnmap(DstBase, DstMdl);
    if (Bounce != NULL) {
      ExFreePoolWithTag(Bounce, RKG_DISP_POOL_TAG);
    }
  }

Done:
  if (Result == STATUS_SUCCESS) {
    Seq = InterlockedIncrement(&RkgDispBltExecSeq);
    if (Seq <= (LONG)RKG_DISP_BLT_LOG_FIRST || (Seq % RKG_DISP_BLT_LOG_EVERY) == 0) {
      const RKG_DISP_BLT_OP *Op = &Rec->Ops[0];

      GpuLog('I', "disp.blt: exec #%ld fence %u kind %s layout %u seg src rec %u sys %u dst rec %u sys %u ops %lu/%lu "
             "bytes %llu sample src %lu/%u dst %lu/%u first src %ld,%ld-%ld,%ld dst %ld,%ld-%ld,%ld -> %s", Seq, Fence,
             (Rec->Kind == RKG_DISP_BLT_KIND_BLT) ? "blt" : "fill", Rec->Layout, Rec->SrcSeg, Rec->SrcSysSeg, Rec->DstSeg,
             Rec->DstSysSeg, Done, Rec->OpCount, Bytes, SrcSample, RKG_DISP_BLT_SAMPLE_POINTS, DstSample,
             RKG_DISP_BLT_SAMPLE_POINTS, Op->Src.left, Op->Src.top, Op->Src.right, Op->Src.bottom, Op->Dst.left,
             Op->Dst.top, Op->Dst.right, Op->Dst.bottom, "STATUS_SUCCESS");
    }
  } else {
    Seq = InterlockedIncrement(&RkgDispBltExecSeq);
    if (Seq <= (LONG)RKG_DISP_BLT_LOG_FIRST || (Seq % RKG_DISP_BLT_LOG_EVERY) == 0) {
      const RKG_DISP_BLT_OP *Op = &Rec->Ops[0];

      GpuLog('W', "disp.blt: exec #%ld fence %u kind %s layout %u seg src rec %u sys %u dst rec %u sys %u ops %lu/%lu "
             "bytes %llu sample src %lu/%u dst %lu/%u first src %ld,%ld-%ld,%ld dst %ld,%ld-%ld,%ld -> 0x%08x (%s)", Seq,
             Fence, (Rec->Kind == RKG_DISP_BLT_KIND_BLT) ? "blt" : "fill", Rec->Layout, Rec->SrcSeg, Rec->SrcSysSeg,
             Rec->DstSeg, Rec->DstSysSeg, Done, Rec->OpCount, Bytes, SrcSample, RKG_DISP_BLT_SAMPLE_POINTS, DstSample,
             RKG_DISP_BLT_SAMPLE_POINTS, Op->Src.left, Op->Src.top, Op->Src.right, Op->Src.bottom, Op->Dst.left,
             Op->Dst.top, Op->Dst.right, Op->Dst.bottom, (ULONG)Result, Why);
    }
  }
  ExFreePool(Ram);
  ExFreePool(W);
  return Result;
}

// ---- 诊断：普通上下文 Blt 的映射查询 --------------------------------------------------------------------------------

// 普通上下文的 Blt 要改由 GPU 拷贝时，源、目的与 DMA 缓冲都得在应用进程的 GPU 地址空间里有映射。这里只回答
// “映射了没有”，复用执行路径的走表；页表由 VidMm 并发更新，读到的是某一时刻的快照，只用于日志。
NTSTATUS
RkgDispBltQueryMapped (_In_opt_ HANDLE hKmdProcess, _In_ ULONG Count, _In_reads_(Count) const ULONG64 *Va,
                       _Out_writes_(Count) ULONG *State, _Out_writes_(Count) ULONG64 *Pa, _Out_ PCSTR *Why)
{
  RKG_DISP_BLT_WALK     *W;
  PHYSICAL_MEMORY_RANGE *Ram;
  RKG_PT_QUERY           Q;
  NTSTATUS               St;
  ULONG                  i;

  *Why = "ok";
  if (Va == NULL || State == NULL || Pa == NULL || Count == 0) {
    *Why = "bad arguments";
    return STATUS_INVALID_PARAMETER;
  }
  for (i = 0; i < Count; i++) {
    State[i] = RKG_DISP_BLT_MAP_NA;
    Pa[i] = 0;
  }
  if (hKmdProcess == NULL) {
    *Why = "no process";
    return STATUS_INVALID_PARAMETER;
  }
  if (KeGetCurrentIrql() != PASSIVE_LEVEL) {             // RkgProcessQueryPt 与 MmCopyMemory 的要求
    *Why = "not at PASSIVE_LEVEL";
    return STATUS_INVALID_DEVICE_STATE;
  }
  St = RkgProcessQueryPt(hKmdProcess, 0, &Q);
  if (!NT_SUCCESS(St) || Q.RootPa == 0) {
    *Why = "no page-table root for the process";
    return NT_SUCCESS(St) ? STATUS_NOT_FOUND : St;
  }
  Ram = MmGetPhysicalMemoryRanges();
  if (Ram == NULL) {
    *Why = "no physical memory map";
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  W = (RKG_DISP_BLT_WALK *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*W), RKG_DISP_POOL_TAG);
  if (W == NULL) {
    ExFreePool(Ram);
    *Why = "no memory for the page-table walk";
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  RtlZeroMemory(W, sizeof(*W));
  W->Root = Q.RootPa & MCUPT_PA_MASK;
  W->Ram = Ram;
  for (i = 0; i < Count; i++) {
    if (Va[i] != 0) {
      State[i] = RkgDispBltVirtToPa(W, Va[i], &Pa[i]) ? RKG_DISP_BLT_MAP_YES : RKG_DISP_BLT_MAP_NO;
    }
  }
  ExFreePool(W);
  ExFreePool(Ram);
  return STATUS_SUCCESS;
}
