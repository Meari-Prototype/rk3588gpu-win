// paging.c：GpuMmu 分页引擎。本文件实现 CreateProcess / DestroyProcess（进程对象、每进程预留区与内核驱动的叶表）、
//   GetRootPageTableSize / SetRootPageTable（根表）、BuildPagingBuffer（生成 UPDATE_PAGE_TABLE / FLUSH_TLB /
//   COPY_PAGE_TABLE_ENTRIES 记录或当场执行，NOTIFY_RESIDENCY 仅做簿记，其余操作记日志后按空操作完成）、
//   RkgPagingExecute（执行一条分页记录，由 ddi.c 的提交路径逐条调用），以及给提交路径的只读查询（预留区是否已链接、走表）。
// 光圈段（段 1）的 MAP/UNMAP 经 RkgPgBuildAperture 写 VOP2 的页表或改指哑页；TRANSFER/FILL/DISCARD_CONTENT、
// VIRTUAL_FILL/VIRTUAL_TRANSFER 不在本驱动的路径上实现，收到时记日志并按空操作完成。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：KMD-MEM-PT
//
// 执行模型：分页记录在 Dev->PagingLock 下执行，有两条路：软件调度时在 SubmitCommandVirtual 的提交线程里同步执行；硬件调度
// 时系统上下文硬件队列的提交由 submit.c 的 RkgHwqRunPagingTable 执行（调度线程，或 PASSIVE 提交时在提交线程当场执行）。
// 立即路径在 BuildPagingBuffer 的调用线程里当场执行。记录执行时 DDI 早已返回，生成时保存的页表 CPU 地址不再可信（第 2 节节首）。
//
// 预留区与链接状态：非系统进程在 CreateProcess 内预留一段 GPU VA（256 MiB），由本文件自管的 128 张叶表承载；这些叶表
// 供内核对象使用（环、tiler 堆等）。预留区的上级表项由本文件在执行 UPDATE 时改写为指向这些叶表，改写过的叶表在链接位
// 数组里置位。VidMm 回收用户映射时不发 NotifyEviction，普通 UPDATE 逐级把上级项置无效：装预留项的 level-1 表被静默
// 释放时，链接位会变陈旧。
// 因此执行 UPDATE 时按级判定（判定在 resvlink.h 的 RkgResvLinkDecide，纯函数，由主机单测覆盖）：level-2 表项被置无效
// 而本进程有自管 level-1 表时，把该项改写为指向该表并重新置位（预留区保持可达，不惊动组）；level-3 表项被置无效
// （第一个 512 GiB 里用户映射一个不剩、整树拆除）时脱链。
// 脱链仅说明预留区不可达，GPU 不一定访问它：没有在途作业的组挂起离槽（group.c 的 RkgGroupVmUnlinked），等预留区重新
// 链接后再绑；有在途作业的组留在槽上，GPU 真访问预留区时才由页错误路径判 FATAL_FAULT。挂起时固件把 CS 现场（含预留区
// 里的 tiler 堆上下文）写回该 VM，所以这一步排在写无效项之前，见 RkgPgExecUpdate 与 resvlink.h 的 RkgResvUnlinkFirst。
//
// 预留区接回：进程销毁全部设备后 level-3 项被置无效、链接位清零；新建设备时 VidMm 复用同一张 level-2 表页重建，页里
// 还留着上次改写的自管 level-1 表指针。因此"原值相同"不足以判定为记录重放：原值相同且链接位全置才算重放，链接位不全
// 时仍然全置并计数；level-3 项写成有效而链接位不全时补一条 'W'。
//
// ---- 记录与 DMA 令牌（记录生成侧与执行侧的约定；遍历规则见 ddi.c 的提交路径） ---------------------------------------------
//   * 每条记录 = RKG_PAGING_REC（wddmif.h，由记录生成侧定义）+ DataBytes 字节附加数据；附加数据随 Op 而定：UPDATE 是
//     DXGK_PTE 数组（16 B/项）。整条字节数 = FIELD_OFFSET(RKG_PAGING_REC, Pte) + DataBytes（8 对齐），在
//     pDmaBufferPrivateData 里首尾相接。这些字节数一律取 wddmif.h 的宏（RKG_PAGING_REC_HDR_BYTES /
//     RKG_PAGING_REC_BYTES / RKG_PAGING_DMA_TOKEN_BYTES），与 ddi.c 的遍历同一份定义。
//   * 每写一条记录，同时往 DMA 缓冲写 8 字节令牌 RKG_PG_DMA_TOKEN{Op, RecBytes} 并前移 pDmaBuffer——dxgkrnl 据此得到
//     非 0 的 DmaBufferSize。提交时（SubmitCommandVirtual 没有 DMA 缓冲的 CPU 指针）：记录条数 = DmaBufferSize / 8，
//     逐条按上式步进 pDmaBufferPrivateData 调 RkgPagingExecute。
//   * 字段复用（RKG_PAGING_REC 的字段名按 UPDATE_PAGE_TABLE 起，另两种操作复用如下）：
//       Op               | CpuVirtual        | StartIndex     | Num            | FirstPteVirtualAddress | DriverProtection | Level | 附加
//       UPDATE_PAGE_TABLE| 目标页表 CPU VA   | 起始 PTE 号    | 项数           | 首项覆盖的 GPU VA      | RKG_PROT_*（注）  | 0..3  | k×DXGK_PTE（REPEAT：1 项）
//       COPY_PT_ENTRIES  | 目的页表 CPU VA   | 目的起始号     | 项数           | 源页表 CPU VA（数值）  | 源起始号         | 0     | 尾：目的表 PA、源表 PA、目的令牌、源令牌
//       FLUSH_TLB        | NULL              | 根表 SegOffset | End − Start    | StartVirtualAddress    | 根表 SegmentId   | 0     | 无
//       MAP/UNMAP_APERTURE| NULL             | 光圈页 IOVA    | 映射页数       | 0                      | 0                | 0     | 无
//     UPDATE 的附加数据 = k×DXGK_PTE + 尾（目标表 PA、锁令牌，16 B），COPY 的附加数据 = 尾（32 B）；尾由 RKG_PG_RF_PT_PA
//     标明、计入 DataBytes（字节数见 wddmif.h 的 RKG_PG_TAIL_UPDATE_BYTES / RKG_PG_TAIL_COPY_BYTES）。
//     注：叶级 UPDATE 的 DriverProtection 在生成时并进该分配的 RKG_ALLOC_PRIV_F_UNCACHED（→ RKG_PROT_UNCACHED），执行时
//     不再访问 hAllocation。叶级 UPDATE 的 AllocSeq 同样在生成时取（该分配的序号，没有为 0），其余操作为 0。
//     Flags 另有本文件私有位 RKG_PG_RF_NOTIFY_EVICTION、RKG_PG_RF_PT_PA。
//
// ---- 计数口径（计数在 Dev->Diag 中，写入口由 wddmif.h 声明，0xE01 布局不变） ------------------------------------------------
//   * op[]（RkgDiagCountPgOp）= BuildPagingBuffer 调用次数（含 multipass 重调）；
//   * UPDATE 的 upd# 日志序号、reserved_hits、evict_notify、resv_unlink、resv_leaf_write、excl_mismatch、halloc_* = 操作数——
//     记录路径只在"MultipassOffset == 0 且本次至少写出一条记录"后记一次；
//   * resv_rewrite = 执行时改写了预留项的记录数（无切块、无重放时 = 操作数，与 reserved_hits 对照）；
//   * resv_unlink 另有执行时来源——静默释放识别（Level ≥ 2 置无效，RkgPgExecUpdate）按记录数记；驱逐通知仍是生成时按
//     操作数记（上面那条）。同一拆除的 lvl 2 + lvl 3 两条记录只有第一条带着未清的链接位 → 仅计一次（识别口径见函数注释）；
//   * records/executed/immediate/insufficient/pte_written/dc_clean/bad 各按对应的记录或执行计；upd# 序号 RkgPgUpdateSeq
//     是日志序号，不是 0xE01 计数，留模块级。
#include "wddmif.h"
#include "mcupt.h"   // 页描述符位与属性模板（全部 AS 共用）
#include "vamap.h"
#include "etw.h"     // 分页操作事件
#include "resvlink.h" // Level 2 / 3 更新时预留区链接位的判定（纯函数，由主机单测覆盖）
#include "hwq.h"      // 写栅栏记录的执行端（RkgHwqFenceRecExecute）
#include "vopmmu.h"   // 光圈段的 MAP/UNMAP 应答（RkgVopMmuApertureMap / Unmap）
#include "pgcoh.h"    // 诊断开关 CohFlushOnMap 的选页判定（纯函数，由主机单测覆盖）

// vmmu.c（VID-MMU-SHAD，影子页表）：两处钩子的入口与进程销毁时的释放。形参与实现逐字相同，实现在 vmmu.c；
//   原型写在这里而不是 render.h——render.h 只放字段，vmmu.c 的实现文件自带同一份声明。**两份声明必须同步改**：
//   形参个数或类型只改一处时链接期没有诊断，调用点会静默错位。
_IRQL_requires_(PASSIVE_LEVEL)
VOID RkgVidShadHook(_In_ PGPU_DEVICE Dev, _In_opt_ PRKG_PROCESS P, _In_ UINT32 Op, _In_ ULONG64 FirstVa, _In_ UINT32 Count,
                    _In_ UINT32 Level, _In_opt_ const volatile ULONG64 *Tab, _In_ UINT32 StartIndex,
                    _In_opt_ const VOID *Src, _In_opt_ const VOID *Dst);
_IRQL_requires_(PASSIVE_LEVEL)
VOID RkgVidShadRelease(_In_opt_ PRKG_PROCESS P);

// =====================================================================================================================
// 0. 常量、类型
// =====================================================================================================================

// DXGK_PTE.PageAddress / PageTableAddress 是页帧号（PA >> 12）：上级表 UPDATE 的 pte raw 0x4972fd 对应下级表
// MmGetPhysicalAddress = 0x4972fd000，按字节地址写出的描述符 0x497003 走表读不到。d3dukmdt.h 的"High 52 bits of 64 bit
// physical address"指 PA 的高 52 位（字段值），不是字段低 12 位为 0。
// 段 0（系统内存）与未就绪时的段 1（光圈段，qai.c 的 BaseAddress = 0）的字段值按页帧号左移；vop_mmu 就绪后的段 1
// 是光圈里的页地址，经 RkgVopMmuAperturePte 查光圈页表换成物理页。全驱动仅经 RKG_DXGK_PTE_PA 或 RkgPgPtePa 取值。
#define RKG_DXGK_PTE_PA(p)       ((ULONG64)((p)->PageAddress) << 12)

#define RKG_PG_LEVELS            4u                // PageTableLevelCount = 4，每级 9 位
#define RKG_PG_PT_ENTRIES        512u              // 一张页表 4 KiB / 8 B
// 令牌字节数与记录头、整条字节数一律用 wddmif.h 的 RKG_PAGING_DMA_TOKEN_BYTES / RKG_PAGING_REC_HDR_BYTES /
// RKG_PAGING_REC_BYTES——与 ddi.c 的消费端同一份定义。
#define RKG_PG_LOG_FIRST         32u               // 前 N 次 UPDATE_PAGE_TABLE 详细日志（'I'），之后 'D'
#define RKG_PG_WARN_FIRST        8u                // 'W' 类日志前 N 次用 'W'，之后 'D'
// 本文件私有的记录 Flags 位（只有 paging.c 生产与消费；wddmif.h 的 RKG_PRF_* 占低 3 位，ddi.c 遍历不看 Flags）
#define RKG_PG_RF_NOTIFY_EVICTION 0x00010000u      // UpdatePageTable.Flags.NotifyEviction（执行时清链接位、不再置位）
#define RKG_PG_RF_PT_PA           0x00020000u      // 附加数据末尾是记录尾（页表物理地址 + 锁令牌，见第 2 节节首；UPDATE 与 COPY 都带）

// 记录尾的字节数取 wddmif.h 的 RKG_PG_TAIL_UPDATE_BYTES / RKG_PG_TAIL_COPY_BYTES（与记录格式同一份定义）

C_ASSERT(sizeof(DXGK_PTE) == 16);
C_ASSERT((RKG_PAGING_REC_HDR_BYTES & 7u) == 0);     // 记录头字节数按 8 对齐（记录在私有数据里首尾相接）
C_ASSERT((RKG_PG_RF_NOTIFY_EVICTION & (RKG_PRF_NEED_AS_FLUSH | RKG_PRF_REPEAT | RKG_PRF_INITIAL_UPDATE)) == 0);
C_ASSERT(((RKG_PG_RF_NOTIFY_EVICTION | RKG_PG_RF_PT_PA) & ~RKG_PRF_PAGING_PRIVATE_MASK) == 0);   // 私有位只在高 16 位
C_ASSERT((RKG_PG_RF_NOTIFY_EVICTION & RKG_PG_RF_PT_PA) == 0);

// RKG_PROCESS（render.h）的 paging.c 私有外壳：RKG_PROCESS 必须是第一个成员。区内 VA 分配器放这里（vamap.h 类型不进 render.h，
// render.h 约定），P.ResvVaAlloc 指向 Kva（叶表齐才指，否则 NULL）。
typedef struct _RKG_PROCESS_X {
  RKG_PROCESS             P;
  VA_ALLOC                Kva;           // [ResvStart, ResvStart + ResvSize)，节点 = vm.c 的 RKG_KMAP（ProcessLock）
} RKG_PROCESS_X;

typedef struct _RKG_PG_DMA_TOKEN {
  UINT32                  Op;             // RKG_POP_*
  UINT32                  RecBytes;       // 对应记录在私有数据里的字节数
} RKG_PG_DMA_TOKEN;
C_ASSERT(sizeof(RKG_PG_DMA_TOKEN) == RKG_PAGING_DMA_TOKEN_BYTES);   // 令牌布局与消费端的"DmaBufferSize / 8"一致

// 分页计数在 Dev->Diag 中（写入函数由 wddmif.h 声明）；本文件只剩日志序号。
static volatile LONG RkgPgUpdateSeq;

// 段号不认识或光圈里没有这一页的日志序号（只用来限频：前 RKG_PG_WARN_FIRST 次 'E'，之后 'D'）
static volatile LONG RkgPgBadPteSeq;
static volatile LONG RkgPgResvOtherTableSeq;   // Level 2 记录的下标盖住预留区所在项、但写的不是覆盖预留区的那张表的次数

// 根表重建后预留区仍未链上的日志序号（RKG_RL_ROOT_UNLINKED；前 RKG_PG_WARN_FIRST 次 'W'，之后 'D'）
static volatile LONG RkgPgRootUnlinkedSeq;

// 执行 UPDATE / COPY 记录时的错误行（记录被拒、level-1 下标与 VA 对不上、有项写成无效）共用的序号：分页风暴时
// 每条记录都可能命中，前 RKG_PG_WARN_FIRST 次写 'E'，之后写 'D'；RKG_PGC_BAD 计数照记
static volatile LONG RkgPgExecErrSeq;

// 下一条执行错误行的级别；*Nth = 这是第几次
static CHAR
RkgPgExecErrLevel (_Out_ LONG *Nth)
{
  *Nth = InterlockedIncrement(&RkgPgExecErrSeq);
  return (*Nth <= (LONG)RKG_PG_WARN_FIRST) ? 'E' : 'D';
}

// hProcess / hKmdProcess（本驱动 CreateProcess 返回的 RKG_PROCESS*）→ 进程对象；
// 不是本驱动的对象或已 DestroyProcess（magic 失效）→ NULL
static PRKG_PROCESS
RkgPgProc (_In_opt_ HANDLE hProcess)
{
  PRKG_PROCESS P = (PRKG_PROCESS)hProcess;

  return (P != NULL && P->Magic == RKG_PROCESS_MAGIC) ? P : NULL;
}

// 分页执行用的进程查找：记录里的 hProcess 可能早于执行就被 DestroyProcess 摘下，对象随后可能已释放，不能再解引用它核 magic。
// 改按设备的活进程表（Dev->ProcList，DevListLock）比指针：表里有且 magic 仍是活值才返回。CreateProcess 建成后挂表，
// DestroyProcess 在 PagingLock 之内摘表；记录路径持 PagingLock 执行，查到的进程在本条记录执行完之前不会被释放。
// 立即路径在 BuildPagingBuffer 里，系统保证 hProcess 存活，同样查表，结果相同。≤ DISPATCH。
static PRKG_PROCESS
RkgPgProcLive (_In_ PGPU_DEVICE Dev, _In_opt_ HANDLE hProcess)
{
  PRKG_PROCESS Found = NULL;
  PLIST_ENTRY  E;
  KIRQL        Irql;

  if (hProcess == NULL) {
    return NULL;
  }
  KeAcquireSpinLock(&Dev->DevListLock, &Irql);
  for (E = Dev->ProcList.Flink; E != &Dev->ProcList; E = E->Flink) {
    PRKG_PROCESS P = CONTAINING_RECORD(E, RKG_PROCESS, DevProcLink);

    if ((HANDLE)P == hProcess) {
      Found = (P->Magic == RKG_PROCESS_MAGIC) ? P : NULL;
      break;
    }
  }
  KeReleaseSpinLock(&Dev->DevListLock, Irql);
  return Found;
}

// hContext → RKG_CONTEXT（核对 magic）。与 ddi.c 的同类助手不同名，因为两者都是该文件的私有函数。
static PRKG_CONTEXT
RkgPgCtx (_In_opt_ HANDLE hContext)
{
  PRKG_CONTEXT C = (PRKG_CONTEXT)hContext;

  return (C != NULL && C->Magic == RKG_CONTEXT_MAGIC) ? C : NULL;
}

// Level（叶 = 0）的一项覆盖多少 GPU VA：4 KiB << (9 × Level)
FORCEINLINE ULONG64
RkgPgCoverage (_In_ ULONG Level)
{
  return 0x1000ull << (9u * Level);
}

// 防御（[推断]）：页表地址必须是内核 VA 才解引用。CPU_VIRTUAL 模式下 VidMm 给的是内核映射；万一给了 GPU VA
// （< 2^48）或用户地址，直接写会蓝屏——拒绝并记日志。
static BOOLEAN
RkgPgKernelVa (_In_opt_ const VOID *Va)
{
  return (Va != NULL && (ULONG_PTR)Va >= (ULONG_PTR)MM_SYSTEM_RANGE_START) ? TRUE : FALSE;
}

// GPU VA 区间 [Lo, Hi) 与 P 的预留区重叠的自管叶表下标范围 [*First, *Last]（第 i 张 = [ResvStart + i×2 MiB, +2 MiB)）；
// 无预留或不重叠 → FALSE。预留项的识别口径 = 覆盖区与预留区重叠，RkgPgLogUpdate 与执行路径相同。
static BOOLEAN
RkgPgResvSlots (_In_ const RKG_PROCESS *P, _In_ ULONG64 Lo, _In_ ULONG64 Hi, _Out_ PULONG First, _Out_ PULONG Last)
{
  ULONG64 End = P->ResvStart + P->ResvSize;
  ULONG64 S;
  ULONG64 E;

  *First = 0;
  *Last = 0;
  if (P->ResvSize == 0 || Hi <= Lo || Hi <= P->ResvStart || Lo >= End) {
    return FALSE;
  }
  S = (Lo > P->ResvStart) ? Lo : P->ResvStart;
  E = (Hi < End) ? Hi : End;
  *First = (ULONG)((S - P->ResvStart) / RKG_RESV_LEAF_SPAN);
  *Last = (ULONG)((E - 1 - P->ResvStart) / RKG_RESV_LEAF_SPAN);
  return TRUE;
}

// 链接位数组里 [First, Last] 这几位逐字原子置位（On）或清位（!On）
static VOID
RkgPgLinkSet (_Inout_ RKG_PROCESS *P, _In_ ULONG First, _In_ ULONG Last, _In_ BOOLEAN On)
{
  ULONG Mask[RKG_RESV_MASK_WORDS];
  ULONG i;

  RtlZeroMemory(Mask, sizeof(Mask));
  for (i = First; i <= Last && i < RKG_RESV_LEAVES; i++) {
    Mask[i / 32u] |= 1u << (i % 32u);
  }
  for (i = 0; i < RKG_RESV_MASK_WORDS; i++) {
    if (Mask[i] == 0) {
      continue;
    }
    if (On) {
      InterlockedOr(&P->LinkedMask[i], (LONG)Mask[i]);
    } else {
      InterlockedAnd(&P->LinkedMask[i], ~(LONG)Mask[i]);
    }
  }
}

// 已链接的叶表张数（日志用；无锁快照）
static ULONG
RkgPgLinkedCount (_In_ const RKG_PROCESS *P)
{
  ULONG N = 0;
  ULONG i;

  for (i = 0; i < RKG_RESV_MASK_WORDS; i++) {
    ULONG W = (ULONG)P->LinkedMask[i];

    while (W != 0) {
      W &= W - 1;
      N++;
    }
  }
  return N;
}

// 预留区上级表脱链时的驱逐钩子。Unlinked = TRUE 是真脱链：Level 3 要把 level-2 表置无效，即该进程第一个 512 GiB 里用户映射
// 一个不剩（进程退出，或进程放掉了这一段的全部分配；推理见 RkgPgExecUpdate 注释）。RkgPgExecUpdate 在写无效项之前调用，
// 预留区这时仍可达；写完之后就不可达，但 GPU 不一定访问它，所以不按页错误杀组：该 VM 有组在 CSG 槽上（ActiveCnt > 0，无锁
// 快照）时交给 group.c 的 RkgGroupVmUnlinked——没有在途作业的组挂起离槽（固件把 CS 现场写回预留区里的 tiler 堆上下文，必须
// 赶在写无效项之前），等预留区重新链接后再绑；有在途作业的组留在槽上，GPU 真访问预留区时 MMU 报页错误，由页错误路径判出错。
// 调用者：BuildPagingBuffer 线程（不持锁）或分页执行（PagingLock 之下）；锁序 PagingLock → HwGate → SchedLock，每个组等
// SUSPEND ack 最多 100 ms，只发生在拆除或空闲时。
// Unlinked = FALSE（NotifyEviction 的生成时调用）只记：同一分页操作里随后的 Level 2 记录会立即接回。
static VOID
RkgPgEvictHook (_In_ PRKG_PROCESS P, _In_ BOOLEAN Unlinked)
{
  ULONG Suspended = 0;
  ULONG KeptBusy = 0;
  ULONG KeptOther = 0;

  if (Unlinked && P->Vm != NULL && P->Vm->ActiveCnt > 0) {
    RkgGroupVmUnlinked(RkgEng(P->Dev), P->Vm, &Suspended, &KeptBusy, &KeptOther);
    // 开发板上见到的脱链都发生在作业全部完成之后；有在途作业时写 'W' 留现场，其余是退出或空闲的常规收尾
    GpuLog(KeptBusy != 0 ? 'W' : 'I', "pg resv evict hook: process %p (pid %p) vm %u AS%ld active %ld: reservation about to be "
           "unlinked with group(s) on CSG slots: %lu idle group(s) suspended off their slots before the entry is written (not a "
           "fault; they bind again once the reservation is relinked), %lu kept with jobs in flight (an MMU fault on the reservation "
           "goes to the page-fault path), %lu kept for other reasons", P, P->Pid, P->Vm->Id, P->Vm->AsId, P->Vm->ActiveCnt,
           Suspended, KeptBusy, KeptOther);
  } else {
    GpuLog(Unlinked ? 'I' : 'W', "pg resv evict hook: process %p (pid %p) vm %u AS%ld active %ld: unlinked (%u/%u linked now); %s",
           P, P->Pid, (P->Vm != NULL) ? P->Vm->Id : 0, (P->Vm != NULL) ? P->Vm->AsId : -1L,
           (P->Vm != NULL) ? P->Vm->ActiveCnt : 0L, RkgPgLinkedCount(P), RKG_RESV_LEAVES,
           Unlinked ? "no groups on CSG slots, nothing to suspend"
                    : "eviction notify: groups untouched (the level-2 relink follows)");
  }
}

// =====================================================================================================================
// 1. PTE 翻译与缓存维护
// =====================================================================================================================

// 页表项 → 物理地址。段 0（系统内存）的 PageAddress 按物理页号左移。段 1 是光圈段（qai.c 无论就绪与否都把它报成
// Aperture 段），PageAddress 是光圈里的页地址而不是系统内存的物理页；渲染引擎按物理地址访问，所以经
// RkgVopMmuAperturePte 查光圈页表换成这一页的物理地址。只看页表在不在、不看就绪位：显示引擎复位期间就绪为 0 而表还在，
// MAP/UNMAP 仍然写表。该页没有映射（表项无效或指向哑页）、不在光圈里、表未建时拒绝，一律不按物理页号左移：
// 那样得到的是光圈内的偏移，当成物理地址写进渲染页表会让 GPU 读写低端的任意物理内存。
// 返返回 FALSE = 不能换算，*Why 是原因（日志用）；可以换算时 *Why = NULL。调用者写无效项并限频记日志。
static BOOLEAN
RkgPgPtePa (_In_ const PGPU_DEVICE Dev, _In_ const DXGK_PTE *In, _Out_ ULONG64 *Pa, _Out_opt_ PCSTR *Why)
{
  (VOID)Dev;
  if (Why != NULL) {
    *Why = NULL;
  }
  *Pa = 0;
  if (In->Segment == RKG_SEG_APERTURE) {
    RKG_VOPMMU_APTE A;

    (VOID)RkgVopMmuAperturePte(In->PageAddress, &A);
    if (A.St == RKG_VOPMMU_APTE_OK) {
      *Pa = A.Pa;
      return TRUE;
    }
    if (Why != NULL) {
      switch (A.St) {
      case RKG_VOPMMU_APTE_RANGE:    *Why = "aperture page address outside the aperture"; break;
      case RKG_VOPMMU_APTE_DUMMY:    *Why = "aperture page not mapped (entry invalid or a dummy page)"; break;
      default:                       *Why = "aperture page table not built (the page address is not a physical page)"; break;
      }
    }
    return FALSE;
  }
  if (In->Segment > RKG_SEG_APERTURE) {
    if (Why != NULL) {
      *Why = "unknown segment";
    }
    return FALSE;
  }
  *Pa = RKG_DXGK_PTE_PA(In);
  return TRUE;
}

// 页表项翻译。!Valid → 0；Level == 0 → 页描述符 = McuPtAttr(属性) | PA；Level >= 1 → 表描述符 = MCUPT_DESC_TABLE | 下级表 PA。
//   属性（mcupt.c 的 McuPtAttr，全部 AS 共用一份模板）：ReadOnly 或 RKG_PROT_READONLY → 只读；NoExecute 或 RKG_PROT_NOEXEC → XN；
//   缓存仅看 RKG_PROT_UNCACHED（生成时已并入该分配的 RKG_ALLOC_PRIV_F_UNCACHED）→ AttrIdx0 非缓存 + 外部共享；否则
//   AttrIdx1 缓存 + 内部共享。本平台 CacheCoherent 恒为 0，不按它判缓存，否则全部页都写成非缓存。
//   Zero/LargePage/PageTablePageSize（GPUMMUCAPS 报不支持）、段号不认识、光圈内缺页或 PA 越过 2^40 → *Bad = TRUE、返回 0
//   （写成无效项，调用者记日志）。
static ULONG64
RkgPteFromDxgk (_In_ const PGPU_DEVICE Dev, _In_ const DXGK_PTE *In, _In_ ULONG Level, _In_ ULONG64 DriverProtection,
                _Out_ BOOLEAN *Bad)
{
  ULONG64 Pa;
  PCSTR   Why = NULL;
  LONG    Nth;

  *Bad = FALSE;
  if (!In->Valid) {
    return 0;
  }
  if (In->Zero || In->LargePage || In->PageTablePageSize != 0 || Level >= RKG_PG_LEVELS) {
    *Bad = TRUE;
    return 0;
  }
  if (!RkgPgPtePa(Dev, In, &Pa, &Why)) {
    // 别的段号、光圈里没有这一页，都说明 VidMm 给了本驱动不能用的地址，写无效项。分页风暴时这种项可能很多，
    // 前 RKG_PG_WARN_FIRST 次用 'E'，之后降 'D'。
    Nth = InterlockedIncrement(&RkgPgBadPteSeq);
    GpuLog(Nth <= (LONG)RKG_PG_WARN_FIRST ? 'E' : 'D',
            "pg pte: segment %u page %llx -> %s, written as invalid (n=%ld)",
            (ULONG)In->Segment, (ULONG64)In->PageAddress, Why, Nth);
    *Bad = TRUE;
    return 0;
  }
  if (Pa >= MCUPT_OA_LIMIT) {
    *Bad = TRUE;                                     // 越界 → 写 0 + 记日志（不排复位）
    return 0;
  }
  if (Level >= 1) {
    return MCUPT_DESC_TABLE | (Pa & MCUPT_PA_MASK);  // 表描述符（LPAE 级 = 3 − Level）
  }
  // 缓存只看 RKG_PROT_UNCACHED：本平台 CacheCoherent 恒 0，按它判会把全部页都写成非缓存
  return McuPtAttr((In->ReadOnly || (DriverProtection & RKG_PROT_READONLY)) ? 1u : 0u,
                   (In->NoExecute || (DriverProtection & RKG_PROT_NOEXEC)) ? 1u : 0u,
                   (DriverProtection & RKG_PROT_UNCACHED) ? 0u : 1u) |
         (Pa & MCUPT_PA_MASK);                       // 页描述符（叶表）
}

// 对页表写入区做 flush + invalidate（返回前完成；≤ DISPATCH，不需要 MDL）。
// 立即路径（BuildPagingBuffer 里 pDmaBuffer == NULL）与记录路径（RkgPagingExecute）都调；Dev 用于 dc_clean 计数。
static VOID
RkgDcCleanRange (_In_ PGPU_DEVICE Dev, _In_ PVOID Va, _In_ SIZE_T Bytes)
{
  if (Bytes == 0) {
    return;
  }
  KeInvalidateRangeAllCaches(Va, (ULONG)Bytes);
  RkgDiagCountPg(Dev, RKG_PGC_DC_CLEAN);
}

// =====================================================================================================================
// 2.9 驱动自留内存区：驱动自己的页与它的一份系统映射（RkgPgOwn*）
//
// 页归谁所有，决定页能不能被 CPU 写：
//   * VidMm 的页（呈现表面的页、栅栏页、页表页）：驱动只有物理地址。MmProbeAndLockPages 要一个这些页的内核 VA，
//     MmGetVirtualForPhysical 在 ARM64 上给的是用户进程地址，MmCopyMemory 能按物理地址读、没有按物理地址写的入口。
//     以前按 PFN 手工填 MDL、自置 MDL_PAGES_LOCKED 再 MmMapLockedPages 的做法被 Driver Verifier 按 0xC4/0x85 判违例
//     （"MmMapLockedPages called to map, but the caller hasn't locked down the MDL pages"），不再走。
//   * 本驱动自己的页：MmAllocatePagesForMdlEx 回的 MDL 页已锁，MmMapLockedPages* 是合法调用，映射可以活得比一次 DDI
//     更长。于是"要写一页、要清一页的缓存"这两件事在归驱动所有的页上都做得到。
//
// 这块区（RKG_PG_OWN）就是本驱动自己的页：一次 MmAllocatePagesForMdlEx + 一次 MmMapLockedPagesSpecifyCache，活到设备停止，
// 不每帧建。页帧号排成升序表，PA → 块内 VA 一次二分，调用方不建任何 MDL。建立失败（池不足、大块拿不到）时 PgOwn 保持
// NULL，所有调用方按"不是本驱动的页"处理，行为与没有这块时相同（呈现退回自建 MDL 的那条路）。
//
// 用途两处：
//   1. 呈现的目的一侧（dispout_blt.c 的 RkgDispBltMapSys）：目的页落在块里时按块内映射写，不自建 MDL、不借标志；
//   2. CohFlushOnMap 的缓存清理（下面的 RkgPgCohFlush）：块里的页有内核 VA，KeFlushIoBuffers 按这份 MDL 做得到。
// =====================================================================================================================

// 块长：一次建立、活到设备停止。呈现的目的矩形最大是一屏（4K 3840×2160×4 = 31.6 MiB），取 32 MiB。
#define RKG_PG_OWN_MAX_BYTES   (32ull << 20)
#define RKG_PG_OWN_MIN_BYTES   (1ull << 20)

typedef struct _RKG_PG_OWN {
  PMDL        Mdl;      // MmAllocatePagesForMdlEx 回的 MDL（页已锁；MmFreePagesFromMdl 归还页）
  PVOID       Va;       // 整块的一份系统映射（MmCached，建一次；MmUnmapLockedPages 解除）
  ULONG64     Bytes;    // 块长 = 页数 × 4 KiB
  ULONG       Pages;    // 页数
  PFN_NUMBER *Pfn;      // 升序页帧号：PA → 块内下标（二分）
} RKG_PG_OWN;

// 堆下沉：把 A[I] 放到 N 个元素里的正确位置（升序）。
static VOID
RkgPgOwnHeapDown (_Inout_updates_(N) PFN_NUMBER *A, _In_ ULONG N, _In_ ULONG I)
{
  for (;;) {
    ULONG L = 2u * I + 1u;
    ULONG R = L + 1u;
    ULONG M = I;

    if (L < N && A[L] > A[M]) {
      M = L;
    }
    if (R < N && A[R] > A[M]) {
      M = R;
    }
    if (M == I) {
      return;
    }
    {
      PFN_NUMBER T = A[I];
      A[I] = A[M];
      A[M] = T;
    }
    I = M;
  }
}

// 页帧号排成升序（堆排序：无递归、无额外内存；8K 页在 PASSIVE 一次建立，不在热路径上）。
static VOID
RkgPgOwnSort (_Inout_updates_(N) PFN_NUMBER *A, _In_ ULONG N)
{
  ULONG I;

  if (N < 2u) {
    return;
  }
  for (I = N / 2u; I > 0u; I--) {
    RkgPgOwnHeapDown(A, N, I - 1u);
  }
  for (I = N; I > 1u; I--) {
    PFN_NUMBER T = A[0];
    A[0] = A[I - 1u];
    A[I - 1u] = T;
    RkgPgOwnHeapDown(A, I - 1u, 0u);
  }
}

// 建立自留区（PASSIVE）。Bytes 夹在 [RKG_PG_OWN_MIN_BYTES, RKG_PG_OWN_MAX_BYTES]。已建立时什么也不做。
// 成功回 STATUS_SUCCESS 并置 Dev->PgOwn；失败回错误码，PgOwn 保持 NULL，调用方走回退。任意 IRQL 无要求（等池）。
_IRQL_requires_(PASSIVE_LEVEL) NTSTATUS
RkgPgOwnOpen (_In_ PGPU_DEVICE Dev, _In_ ULONG64 Bytes)
{
  RKG_PG_OWN *O;
  PPFN_NUMBER Src;
  PHYSICAL_ADDRESS Lo;
  PHYSICAL_ADDRESS Hi;
  PHYSICAL_ADDRESS Skip;
  ULONG       I;

  if (Dev == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  if (Dev->PgOwn != NULL) {
    return STATUS_SUCCESS;
  }
  if (Bytes < RKG_PG_OWN_MIN_BYTES) {
    Bytes = RKG_PG_OWN_MIN_BYTES;
  }
  if (Bytes > RKG_PG_OWN_MAX_BYTES) {
    Bytes = RKG_PG_OWN_MAX_BYTES;
  }
  Bytes = (Bytes + RKG_PAGE_SIZE - 1) & ~(RKG_PAGE_SIZE - 1);
  O = (RKG_PG_OWN *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*O), RKG_POOL_TAG);   // 已清零
  if (O == NULL) {
    GpuLog('W', "pg own: no pool for the driver-managed block (%llu bytes)", Bytes);
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  // 40 位以内（与页表项的地址宽度同一口径），写合并以外用缓存映射：这块页只经 CPU 读写，GPU 不直接访问。
  Lo.QuadPart = 0;
  Hi.QuadPart = (LONGLONG)(MCUPT_OA_LIMIT - 1ull);
  Skip.QuadPart = 0;
  O->Mdl = MmAllocatePagesForMdlEx(Lo, Hi, Skip, (SIZE_T)Bytes, MmCached, MM_ALLOCATE_FULLY_REQUIRED);
  if (O->Mdl == NULL) {
    GpuLog('W', "pg own: MmAllocatePagesForMdlEx(%llu bytes, cached) failed: the driver-managed block stays absent and the "
           "callers keep their fallback", Bytes);
    ExFreePoolWithTag(O, RKG_POOL_TAG);
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  O->Bytes = (ULONG64)MmGetMdlByteCount(O->Mdl);
  O->Pages = (ULONG)(O->Bytes >> PAGE_SHIFT);
  if (O->Pages == 0u) {
    MmFreePagesFromMdl(O->Mdl);
    ExFreePool(O->Mdl);
    ExFreePoolWithTag(O, RKG_POOL_TAG);
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  O->Pfn = (PFN_NUMBER *)ExAllocatePool2(POOL_FLAG_NON_PAGED, (SIZE_T)O->Pages * sizeof(PFN_NUMBER), RKG_POOL_TAG);
  if (O->Pfn == NULL) {
    MmFreePagesFromMdl(O->Mdl);
    ExFreePool(O->Mdl);
    ExFreePoolWithTag(O, RKG_POOL_TAG);
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  // 页帧号按升序存一份：MmAllocatePagesForMdlEx 给的顺序不保证，二分要排好。
  Src = MmGetMdlPfnArray(O->Mdl);
  for (I = 0; I < O->Pages; I++) {
    O->Pfn[I] = Src[I];
  }
  RkgPgOwnSort(O->Pfn, O->Pages);
  O->Va = MmMapLockedPagesSpecifyCache(O->Mdl, KernelMode, MmCached, NULL, FALSE,
                                       NormalPagePriority | MdlMappingNoExecute);
  if (O->Va == NULL) {
    GpuLog('W', "pg own: MmMapLockedPagesSpecifyCache(%lu pages, cached) failed: the driver-managed block stays absent",
           O->Pages);
    ExFreePoolWithTag(O->Pfn, RKG_POOL_TAG);
    MmFreePagesFromMdl(O->Mdl);
    ExFreePool(O->Mdl);
    ExFreePoolWithTag(O, RKG_POOL_TAG);
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  Dev->PgOwn = O;
  GpuLog('I', "pg own: driver-managed block of %llu bytes (%lu page(s)) mapped once, cached; present destinations and the "
         "CohFlushOnMap cleanup use it by physical address, no MDL is built per operation", O->Bytes, O->Pages);
  return STATUS_SUCCESS;
}

// 拆自留区（PASSIVE；设备停止/移除时调一次）。没建过时什么也不做。
_IRQL_requires_(PASSIVE_LEVEL) VOID
RkgPgOwnClose (_In_ PGPU_DEVICE Dev)
{
  RKG_PG_OWN *O;

  if (Dev == NULL) {
    return;
  }
  O = Dev->PgOwn;
  if (O == NULL) {
    return;
  }
  Dev->PgOwn = NULL;                                // 先摘下来：之后的查找一律按"没有这块"处理
  if (O->Va != NULL && O->Mdl != NULL) {
    MmUnmapLockedPages(O->Va, O->Mdl);
  }
  if (O->Pfn != NULL) {
    ExFreePoolWithTag(O->Pfn, RKG_POOL_TAG);
  }
  if (O->Mdl != NULL) {
    MmFreePagesFromMdl(O->Mdl);
    ExFreePool(O->Mdl);
  }
  ExFreePoolWithTag(O, RKG_POOL_TAG);
}

// [Pa, Pa+Bytes) 整段落在自留区的一页里时回块内的内核可写地址，否则回 NULL。不建 MDL、不分配。
// 不加锁：PgOwn 的建立与释放都在 PASSIVE（建立一次、停止时释放一次），查询方只在设备运行期间进来。
_IRQL_requires_max_(DISPATCH_LEVEL) PVOID
RkgPgOwnMap (_In_ const PGPU_DEVICE Dev, _In_ ULONG64 Pa, _In_ ULONG Bytes)
{
  RKG_PG_OWN *O;
  ULONG64     Frame;
  ULONG       Lo;
  ULONG       Hi;
  ULONG       Mid;

  if (Dev == NULL || Bytes == 0u) {
    return NULL;
  }
  O = Dev->PgOwn;
  if (O == NULL || O->Va == NULL || O->Pfn == NULL) {
    return NULL;
  }
  Frame = Pa >> PAGE_SHIFT;
  if (Bytes > (ULONG)(RKG_PAGE_SIZE - (Pa & (RKG_PAGE_SIZE - 1)))) {
    return NULL;                                   // 跨页：调用方按页查
  }
  Lo = 0;
  Hi = O->Pages;
  while (Lo < Hi) {
    Mid = Lo + (Hi - Lo) / 2u;
    if ((ULONG64)O->Pfn[Mid] == Frame) {
      return (PVOID)((PUCHAR)O->Va + (ULONG64)Mid * RKG_PAGE_SIZE + (Pa & (RKG_PAGE_SIZE - 1)));
    }
    if ((ULONG64)O->Pfn[Mid] < Frame) {
      Lo = Mid + 1u;
    } else {
      Hi = Mid;
    }
  }
  return NULL;
}

// 自留区的块长（0 = 没建）。只进日志与单测。
_IRQL_requires_max_(DISPATCH_LEVEL) ULONG64
RkgPgOwnBytes (_In_ const PGPU_DEVICE Dev)
{
  return (Dev != NULL && Dev->PgOwn != NULL) ? Dev->PgOwn->Bytes : 0ull;
}

// 块内第 Index 页的物理地址（0 = 没建或越界）。只给主机单测与诊断用：块里的页是驱动自己的页，测试要拿一个它的物理地址
// 才能造出一张指到块里的页表。≤ DISPATCH。
_IRQL_requires_max_(DISPATCH_LEVEL) ULONG64
RkgPgOwnPagePa (_In_ const PGPU_DEVICE Dev, _In_ ULONG Index)
{
  RKG_PG_OWN *O = (Dev != NULL) ? Dev->PgOwn : NULL;

  return (O != NULL && O->Pfn != NULL && Index < O->Pages) ? ((ULONG64)O->Pfn[Index] << PAGE_SHIFT) : 0ull;
}

// ---- 诊断开关 CohFlushOnMap：新映射页的选页、缓存清理与计数 ------------------------------------------------------------
// 用途：区分"GPU 读到的旧内容来自 CPU 缓存里该物理页的旧脏行"。同一物理页曾有写回映射（清零或上一个使用者）而改作写合并
//   映射之前没有清理时，旧脏行随时可能被逐出，覆盖 CPU 经写合并映射写下的内容。开关打开时，叶级 UPDATE_PAGE_TABLE 记录
//   写页表项之前把这些项指向的页选出来：归本驱动所有的页（自留区）真做缓存清理，其余的只计数。
// 清理靠什么做：缓存维护的两个入口都按虚拟地址取内存 —— KeFlushIoBuffers 描述的内存由 MDL 给出、MDL 必须是锁住的
//   （原文 "flushes the memory region described by an MDL from caches of all processors"
//   [参考: ext-src/ms-learn-dma-cache/nf-wdm-keflushiobuffers.md]），KeInvalidateRangeAllCaches 直接要一个 VA；而记录里只有
//   PTE 的物理地址。按物理地址也换不出可用的 VA：MmProbeAndLockPages 要一个这些页的内核 VA，MmGetVirtualForPhysical 在 ARM64
//   上给的是用户进程地址，MmCopyMemory 能按物理地址读、没有按物理地址写的入口。手工填 PFN 再借 MDL_PAGES_LOCKED 建映射是
//   以前的做法：Driver Verifier 按 0xC4/0x85（"MmMapLockedPages called to map, but the caller hasn't locked down the MDL
//   pages"）判违例，页在换算与映射之间被回收时还是写已释放的页，因此不再走。
// 现在的做法：归本驱动所有的页（自留区，上面 2.9 节）有内核 VA，也有一份页已锁的 MDL，清理就在它们身上做 ——
//   KeFlushIoBuffers(自留区的 MDL, FALSE, TRUE)（CPU 写 → 设备读）把这一批里属于自留区的页的脏行一次写回。不属于自留区的页
//   （VidMm 的用户分配）仍只有物理地址，只计数：清理它们要等它们也归驱动所有，或交给能拿到这些页 VA 的一方。
// 选页：RkgPgCohFlushPick（pgcoh.h）——叶级、有效、非 REPEAT 的项；换算不出物理地址的项另计。
// 执行点：RkgPgExecUpdate 写表之前，有三条路径，都不持自旋锁：记录路径在提交线程、持 Dev->PagingLock；系统上下文硬件
//   队列的分页命令表由 submit.c 的 RkgHwqRunPagingTable 执行（调度线程，或 PASSIVE 时在提交调用线程当场执行），持
//   SysRunLock 与 PagingLock；立即路径在 BuildPagingBuffer 的调用线程。三处 IRQL 都不高于 DISPATCH。执行时比生成时更靠近
//   GPU 的首次访问。
// 日志：首次一行 'I'；累计选中的页数每跨过 RKG_PG_COH_LOG_EVERY 的整数倍写一行计数（含换算不出物理地址的项与不属于
//   自留区的项）。开关关时不调用本函数、不计数、不写日志。
#define RKG_PG_COH_LOG_EVERY 4096u
static volatile LONG   RkgPgCohOnLogged;      // 首行写过没有
static volatile LONG64 RkgPgCohSelected;      // 累计选中的页数
static volatile LONG64 RkgPgCohSkipXlate;     // 换算不出物理地址的项数
static volatile LONG64 RkgPgCohFlushed;       // 累计在自留区里真做过缓存清理的页数
static volatile LONG64 RkgPgCohSkipForeign;   // 累计不属于自留区、只计数的页数

_IRQL_requires_max_(DISPATCH_LEVEL)
static VOID
RkgPgCohFlush (_In_ const PGPU_DEVICE Dev, _In_ const RKG_PAGING_REC *Hdr, _In_reads_(_Inexpressible_(Num)) const DXGK_PTE *Ptes)
{
  BOOLEAN Repeat = (Hdr->Flags & RKG_PRF_REPEAT) ? TRUE : FALSE;
  ULONG64 Pa;
  ULONG64 Before;
  ULONG64 After;
  ULONG   Picked = 0;
  ULONG   Xlate = 0;
  ULONG   Flush = 0;
  ULONG   Foreign = 0;
  ULONG   i;

  if (InterlockedExchange(&RkgPgCohOnLogged, 1) == 0) {
    GpuLog('I', "pg: CohFlushOnMap on: the pages each leaf update maps are flushed when they belong to the driver (the "
           "driver-managed block, where a locked MDL and a kernel address exist) and only counted otherwise (a VidMm page "
           "given only by its physical address cannot be locked or mapped, and a borrowed MDL_PAGES_LOCKED mapping is what "
           "verifier 0xC4/0x85 rejects)");
  }
  // Num 已由调用方核过不超过 512。不改表、不建 MDL；只在自留区的页上做缓存维护。
  for (i = 0; i < (ULONG)Hdr->Num; i++) {
    if (!RkgPgCohFlushPick((uint32_t)Hdr->Level, (uint32_t)Ptes[i].Valid, Repeat ? 1u : 0u)) {
      continue;
    }
    Picked++;
    if (!RkgPgPtePa(Dev, &Ptes[i], &Pa, NULL) || Pa >= MCUPT_OA_LIMIT) {
      Xlate++;                                       // 写表时按无效项写，这里只计数
      continue;
    }
    if (RkgPgOwnMap(Dev, Pa, 1u) != NULL) {
      Flush++;                                       // 自留区的页：有 VA、有已锁的 MDL，下面一次写回
    } else {
      Foreign++;
    }
  }
  if (Picked == 0) {
    return;
  }
  if (Flush != 0 && Dev != NULL && Dev->PgOwn != NULL) {
    // CPU 写 → 设备读：把这一批里属于自留区的页的脏行写回，GPU 经这些项首次访问之前旧内容不再被逐出覆盖。
    KeFlushIoBuffers(Dev->PgOwn->Mdl, FALSE, TRUE);
    (VOID)InterlockedAdd64(&RkgPgCohFlushed, (LONG64)Flush);
  }
  if (Xlate != 0) {
    (VOID)InterlockedAdd64(&RkgPgCohSkipXlate, (LONG64)Xlate);
  }
  if (Foreign != 0) {
    (VOID)InterlockedAdd64(&RkgPgCohSkipForeign, (LONG64)Foreign);
  }
  After = (ULONG64)InterlockedAdd64(&RkgPgCohSelected, (LONG64)Picked);
  Before = After - Picked;
  if (Before / RKG_PG_COH_LOG_EVERY != After / RKG_PG_COH_LOG_EVERY) {
    LONG64 SkXlate = InterlockedCompareExchange64(&RkgPgCohSkipXlate, 0, 0);
    LONG64 SkForeign = InterlockedCompareExchange64(&RkgPgCohSkipForeign, 0, 0);
    LONG64 Flushed = InterlockedCompareExchange64(&RkgPgCohFlushed, 0, 0);

    GpuLog('I', "pg: CohFlushOnMap: %llu page(s) selected, %lld untranslatable entry, %lld flushed in the driver-managed "
           "block, %lld left as counters (a page given only by its physical address cannot be locked or mapped)",
           After, SkXlate, Flushed, SkForeign);
  }
}

// =====================================================================================================================
// 2. 执行（立即路径与记录路径共用；幂等：重写同值 PTE 无副作用，同一记录原序重放安全）
//
// 页表 CPU 地址的有效期：`PageTableAddress.CpuVirtual` 只说是"要更新的页表的 CPU 地址"，没写有效到什么时候
//   [SDK: shared/d3dkmddi.h 的 DXGK_PAGETABLEUPDATEADDRESS]
//   [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgk_pagetableupdateaddress.md]；
//   CPU_VIRTUAL 模式按文档是不用分页缓冲、把 UpdatePageTable 当立即操作做的模式
//   [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/tile-resources.md:57-59]。本驱动把它记成记录延后执行，
//   因此按"只在 DDI 调用期间有效"处理。开发板实测（小转储与蓝屏前日志）：硬件调度下强杀进程后，调度线程执行系统队列上
//   暂存的记录时进程对象还在，页表的 CPU 映射已经撤掉，按保存的地址写蓝屏 0x50；系统队列的进度栅栏在记录执行完才推进
//   （submit.c 的 RkgHwqRunSystemQueue），即 VidMm 撤表没有等这笔已交未执行的提交。
// 记录路径的做法：
//   * 生成时（DDI 内，CPU 地址有效）IoAllocateMdl + MmProbeAndLockPages 锁住目标页表页（COPY 是目的与源两张），
//     取一个令牌连同物理地址放进记录尾（RKG_PG_RF_PT_PA）。锁住才写记录：VidMm 在记录执行完之前回收不了这一页；
//   * 执行时按令牌查旁表（Dev->PgPtList）。查不到 = 这条已经结束（重复执行、系统重提交的副本、复位后的重放）→ 作废、
//     一项不写（RkgPgPtOpen 的 RKG_PG_PT_FINISHED）；查到再核对保存的 CPU 地址仍映射到记录里的物理地址
//     （MmGetPhysicalAddress 不解引用，没有映射时为 0）：不是 = VidMm 已撤掉这张表，作废（RKG_PG_PT_GONE）；
//   * 读写页表一律经旁表里那个已锁 MDL 建的系统映射，不再经保存的地址访问。这一条正是本单的修法：开发板实测的两起
//     蓝屏（0x50 写已释放的页、Verifier 0xC4/0x85 "MmMapLockedPages called to map, but the caller hasn't locked down the
//     MDL pages"）都发生在"核对保存的地址之后再写"的窗口里——核对那一刻页还是好的，写的时候 VidMm 已经回收了它；
//   * 这份映射的缓存属性与次序：请求 MmWriteCombined（页已有类型时沿用已有类型，没有时与 VidMm 缺省的写合并一致，不形成
//     属性别名，见 RkgPgPtOpen）；经它 写前清理 → dsb → 写 → dsb → 写后清理 → dsb，清理一律用这份映射的地址、在
//     RkgPgPtClose 之前做（万一落到别名时的规避办法与 Arm ARM 原文见 RkgPgExecUpdate）；之后照旧 TLB 失效（RkgPgAsFlush）；
//   * hProcess 已被 DestroyProcess 摘下的记录作废（RkgPgProcLive）：该进程的 AS 已不再指向这些表，VidMm 随时回收它们；
//   * 每条记录的每一条结束路径都结束这把锁（执行完、作废、被丢弃、设备停止）：RkgPgPtUnlock 按令牌查，查不到即视为
//     已结束（幂等）。判据只有一个——同一令牌的这条记录以后还可能被执行吗：可能执行的不能结束（结束了，执行时就按
//     "已结束的副本"作废、一项不写）。各调用点的结论见 2.9 节节首；
//   * 一把锁活多久：从取锁到"这条记录不会再执行"为止，可能跨好几次生成调用（一份分页缓冲里的记录要到提交之后才执行）。
//     系统会把建好的分页缓冲留在手里、之后不再提交（开发板实测：每份缓冲里通常一条更新、一条 FLUSH_TLB，停止时还有
//     几百把锁），这种缓冲里的记录永远不会执行、也没有回调告诉驱动。因此每份缓冲有一个批次号（Dev->PgPtBatch，见
//     RkgPgPtBufferEnter），设备停止时按批次结束它们（RkgPgPtEndBuiltBuffers）；
//   * 生成时写不下（RkgPgEmit 返回 INSUFFICIENT）只结束没写进缓冲的那一条：本次调用已写进缓冲的记录照样会被提交执行
//     （VidMm 先提交当前缓冲、再换缓冲按 MultipassOffset 续写，见 RkgPgBuildUpdate）。在这里把已写记录的锁也结束，
//     开发板上一张 512 项的 level-2 表拆成 284 + 228 两块时，第一块执行时报 "already finished" 被作废，
//     [0, 1 GiB) 整段不可达（开发板实测）。
//   * 锁不住（资源不足、地址不可锁）时这条不排队：在 DDI 内核对保存的地址仍是同一张表，然后按立即路径当场写。
//     不返回失败码也不逼系统重调（理由见 RkgPgBuildUpdate 的注释）。
// 立即路径在 DDI 里，直接用 CpuVirtual，不锁页。
// =====================================================================================================================

// 执行时访问一张页表用的地址（RkgPgPtOpen / RkgPgPtClose）
typedef struct _RKG_PG_PTMAP {
  volatile ULONG64 *Tab;       // 页表第 0 项：旁表里的 MDL 建的系统映射，或立即路径的 CpuVirtual
  struct _RKG_PG_PTLOCK *Lock; // 旁表项；NULL = 立即路径（没有锁）
} RKG_PG_PT_MAP;

// 旁表项（Dev->PgPtList，Dev->PgPtLock）：生成时锁住的一张页表页。记录里只带 Token，MDL 与打开期间的映射留在这里。
typedef struct _RKG_PG_PTLOCK {
  LIST_ENTRY Link;
  ULONG64    Token;            // Dev->PgPtNextToken 发的序号（单调递增、永不复用）
  ULONG64    Batch;            // 取锁时 Dev->PgPtBatch：这一页的锁属于哪一份分页缓冲（设备停止时按它分"系统没提交的"与"正在生成的那一份"）
  ULONG64    Pa;               // 锁住这一页时的物理地址（= 记录尾里的值）
  PMDL       Mdl;              // MmProbeAndLockPages 锁住的单页 MDL
  PVOID      Map;              // 打开期间的系统映射（RkgPgPtOpen 建、RkgPgPtClose 解）
} RKG_PG_PTLOCK;

// RkgPgPtOpen 的结果：调用方按它决定写不写、怎么记日志
typedef enum _RKG_PG_PT_ST {
  RKG_PG_PT_OK = 0,            // 可以写（M->Tab 有效）
  RKG_PG_PT_FINISHED,          // 令牌已结束（重复执行 / 重提交的副本）：作废
  RKG_PG_PT_GONE,              // 保存的 CPU 地址已不映射记录的物理地址：作废
  RKG_PG_PT_NOMAP,             // 锁着的页建不出系统映射：作废（不退回 CPU 地址）
  RKG_PG_PT_BUSY               // 令牌在表里，但正被另一条路径打开：作废，且**不结束这把锁**（由持有者收尾）
} RKG_PG_PT_ST;

static volatile LONG RkgPgPtGoneSeq;      // 记录因页表已撤而作废的次数（日志序号；计数并入 bad）
static volatile LONG RkgPgPtDup;          // 令牌查不到（重复执行 / 重提交的副本）的次数
static volatile LONG RkgPgPtMapFail;      // 锁着的页建不出系统映射的次数
static volatile LONG RkgPgPtLockFail;     // 生成时锁不住页表页的次数（这条记录改在 DDI 内当场写）
static volatile LONG RkgPgPtFallback;     // 锁不住后改走立即路径的次数（日志序号）
static volatile LONG RkgPgPtBusy;         // 令牌在表里却已被另一条路径打开的次数（不该发生，日志序号）

// 一份分页缓冲的边界（只在 RkgDxgkBuildPagingBuffer 的入口与返回前调，此时没有记录在执行）。
// 系统每换一份缓冲（含写不下之后换缓冲续写、以及停止之后重新开始）时，私有数据游标不再接着上一次交回的位置：
// 这时批次号 +1，缓冲里将要取的锁都记在新批次上。同一份缓冲的后续调用接着上一次的位置，批次号不变。
// 立即路径（pDmaBuffer == NULL）没有缓冲、也不取锁，两个函数都不动状态。
static VOID
RkgPgPtBufferEnter (_In_ PGPU_DEVICE Dev, _In_ const DXGKARG_BUILDPAGINGBUFFER *A)
{
  if (A->pDmaBuffer == NULL || A->pDmaBufferPrivateData == NULL) {
    return;
  }
  if ((LONG64)(ULONG_PTR)A->pDmaBufferPrivateData != InterlockedCompareExchange64(&Dev->PgPtBufEnd, 0, 0)) {
    (VOID)InterlockedIncrement64(&Dev->PgPtBatch);   // 换了一份缓冲：上一份已经交给系统（提交过，或系统没提交）
  }
}

static VOID
RkgPgPtBufferLeave (_In_ PGPU_DEVICE Dev, _In_ const DXGKARG_BUILDPAGINGBUFFER *A)
{
  if (A->pDmaBuffer == NULL || A->pDmaBufferPrivateData == NULL) {
    return;
  }
  InterlockedExchange64(&Dev->PgPtBufEnd, (LONG64)(ULONG_PTR)A->pDmaBufferPrivateData);   // 交回时的游标
}

// 生成时锁住一张页表页并登记令牌（DDI 内，CPU 地址有效）。成功返回 TRUE、*Pa 是这一页的物理地址、*Token ≠ 0；
// 锁不住（地址不是页对齐的内核地址、MDL 分配失败、MmProbeAndLockPages 抛异常、锁住的页的 PFN 与 MmGetPhysicalAddress
// 对不上、旁表项分配失败）返回 FALSE ——
// 调用方不给这条记录排队，改为在 DDI 内当场写（见 RkgPgBuildUpdate 的注释）。
// ≤ DISPATCH（IoAllocateMdl 与 MmProbeAndLockPages 对不分页地址的要求）。
_IRQL_requires_max_(DISPATCH_LEVEL)
static BOOLEAN
RkgPgPtLock (_In_ PGPU_DEVICE Dev, _In_opt_ const VOID *Va, _Out_ ULONG64 *Pa, _Out_ ULONG64 *Token)
{
  RKG_PG_PTLOCK   *L;
  PHYSICAL_ADDRESS Phys;
  PFN_NUMBER       Pfn0;
  PMDL             Mdl;
  KIRQL            Irql;
  LONG             Nth;
  NTSTATUS         Ex = STATUS_SUCCESS;

  *Pa = 0;
  *Token = 0;
  if (Va == NULL || !RkgPgKernelVa(Va) || ((ULONG_PTR)Va & (RKG_PAGE_SIZE - 1)) != 0) {
    Nth = InterlockedIncrement(&RkgPgPtLockFail);
    GpuLog(Nth <= (LONG)RKG_PG_WARN_FIRST ? 'E' : 'D', "pg pt lock: %p is not a page-aligned kernel address: the paging record is not "
           "queued (n=%ld)", Va, Nth);
    return FALSE;
  }
  Mdl = IoAllocateMdl((PVOID)Va, (ULONG)RKG_PAGE_SIZE, FALSE, FALSE, NULL);
  if (Mdl == NULL) {
    Nth = InterlockedIncrement(&RkgPgPtLockFail);
    GpuLog(Nth <= (LONG)RKG_PG_WARN_FIRST ? 'E' : 'D', "pg pt lock: no MDL for page table %p: the paging record is not queued (n=%ld)",
           Va, Nth);
    return FALSE;
  }
  // 不再 MmInitializeMdl：IoAllocateMdl 已初始化 MDL 头，MmInitializeMdl 会把 MdlFlags 清零，冲掉 IoAllocateMdl 设的
  // 分配类标志（MDL_ALLOCATED_FIXED_SIZE），IoFreeMdl 就把它还错地方 [SDK: km/wdm.h 的 MmInitializeMdl]
  // [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/kernel/using-mdls.md:29]
  __try {
    MmProbeAndLockPages(Mdl, KernelMode, IoModifyAccess);
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    Ex = GetExceptionCode();
  }
  if (!NT_SUCCESS(Ex)) {
    IoFreeMdl(Mdl);                                  // 页没锁上，MDL 没有页面引用要放
    Nth = InterlockedIncrement(&RkgPgPtLockFail);
    GpuLog(Nth <= (LONG)RKG_PG_WARN_FIRST ? 'E' : 'D', "pg pt lock: MmProbeAndLockPages raised 0x%08x for page table %p: the paging "
           "record is not queued (n=%ld)", Ex, Va, Nth);
    return FALSE;
  }
  if (Va == NULL) {                                  // 分析器看不进 RkgPgKernelVa：这里显式判空
    MmUnlockPages(Mdl);
    IoFreeMdl(Mdl);
    return FALSE;
  }
  Phys = MmGetPhysicalAddress((PVOID)Va);            // 锁住之后取：与记录尾里的值同一次观测
  if (Phys.QuadPart == 0) {
    // 锁上了却换不出物理地址：执行时无从核对，这条记录写出去只会被作废（一项不写），按锁不住处理
    MmUnlockPages(Mdl);
    IoFreeMdl(Mdl);
    Nth = InterlockedIncrement(&RkgPgPtLockFail);
    GpuLog(Nth <= (LONG)RKG_PG_WARN_FIRST ? 'E' : 'D', "pg pt lock: page table %p has no physical address after locking: the paging "
           "record is not queued (n=%ld)", Va, Nth);
    return FALSE;
  }
  // 锁住的页必须就是记录尾要写进去的那一页：执行时经这个 MDL 建映射写，记录尾的 PA 只用来核对 VidMm 没撤表。两者不是
  // 同一页（PA 不页对齐、或 MDL 的 PFN 与 MmGetPhysicalAddress 不等）时，经 MDL 写下的项落不到 GPU 走表读的那一页，
  // 按锁不住处理（走调用方的退路）。
  Pfn0 = MmGetMdlPfnArray(Mdl)[0];
  if (((ULONG64)Phys.QuadPart & (RKG_PAGE_SIZE - 1)) != 0 || (ULONG64)Pfn0 != ((ULONG64)Phys.QuadPart >> PAGE_SHIFT)) {
    MmUnlockPages(Mdl);
    IoFreeMdl(Mdl);
    Nth = InterlockedIncrement(&RkgPgPtLockFail);
    GpuLog(Nth <= (LONG)RKG_PG_WARN_FIRST ? 'E' : 'D', "pg pt lock: page table %p: field MDL PFN[0] is %llx, want pa >> %u = %llx "
           "(MmGetPhysicalAddress %llx, page-aligned %u): the locked page is not the table page, the paging record is not queued "
           "(n=%ld)", Va, (ULONG64)Pfn0, (ULONG)PAGE_SHIFT, (ULONG64)Phys.QuadPart >> PAGE_SHIFT, (ULONG64)Phys.QuadPart,
           (((ULONG64)Phys.QuadPart & (RKG_PAGE_SIZE - 1)) == 0) ? 1u : 0u, Nth);
    return FALSE;
  }
  L = ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*L), RKG_POOL_TAG);
  if (L == NULL) {
    MmUnlockPages(Mdl);
    IoFreeMdl(Mdl);
    Nth = InterlockedIncrement(&RkgPgPtLockFail);
    GpuLog(Nth <= (LONG)RKG_PG_WARN_FIRST ? 'E' : 'D', "pg pt lock: no non-paged memory for page table %p: the paging record is not "
           "queued (n=%ld)", Va, Nth);
    return FALSE;
  }
  RtlZeroMemory(L, sizeof(*L));
  L->Mdl = Mdl;
  L->Pa = (ULONG64)Phys.QuadPart;
  L->Token = (ULONG64)InterlockedIncrement64(&Dev->PgPtNextToken);
  L->Batch = (ULONG64)InterlockedCompareExchange64(&Dev->PgPtBatch, 0, 0);
  KeAcquireSpinLock(&Dev->PgPtLock, &Irql);
  InsertTailList(&Dev->PgPtList, &L->Link);
  InterlockedIncrement64(&Dev->PgPtLocked);
  InterlockedIncrement64(&Dev->PgPtInFlight);
  KeReleaseSpinLock(&Dev->PgPtLock, Irql);
  *Pa = L->Pa;
  *Token = L->Token;
  return TRUE;
}

// 结束一条令牌锁住的页表（MmUnmapLockedPages（打开过时）+ MmUnlockPages + IoFreeMdl + 放旁表项）。
// 幂等：Token 为 0 或旁表里查不到 = 已经结束，不报错、不计数 —— 系统会复制与重提交记录，同一条令牌的第二个副本查不到。
// 返回 TRUE = 这一次真的结束了一项。≤ DISPATCH。
_IRQL_requires_max_(DISPATCH_LEVEL)
static BOOLEAN
RkgPgPtUnlock (_In_ PGPU_DEVICE Dev, _In_ ULONG64 Token)
{
  RKG_PG_PTLOCK *L = NULL;
  PLIST_ENTRY    E;
  KIRQL          Irql;
  PVOID          Map = NULL;

  if (Dev == NULL || Token == 0) {
    return FALSE;
  }
  KeAcquireSpinLock(&Dev->PgPtLock, &Irql);
  for (E = Dev->PgPtList.Flink; E != &Dev->PgPtList; E = E->Flink) {
    RKG_PG_PTLOCK *C = CONTAINING_RECORD(E, RKG_PG_PTLOCK, Link);

    if (C->Token == Token) {
      RemoveEntryList(&C->Link);
      InitializeListHead(&C->Link);
      L = C;
      Map = C->Map;
      break;
    }
  }
  if (L != NULL) {
    InterlockedIncrement64(&Dev->PgPtUnlocked);
    InterlockedDecrement64(&Dev->PgPtInFlight);
  }
  KeReleaseSpinLock(&Dev->PgPtLock, Irql);
  if (L == NULL) {
    return FALSE;
  }
  if (Map != NULL) {
    // 防御：打开之后没关上就结束（不该发生：执行侧在每条结束路径上都先 RkgPgPtClose）。残留的映射先解掉再解锁
    GpuLog('W', "pg pt unlock: token %llu is still mapped at %p (open without close); unmapped before the pages are unlocked",
           Token, Map);
    MmUnmapLockedPages(Map, L->Mdl);
  }
  MmUnlockPages(L->Mdl);
  IoFreeMdl(L->Mdl);
  ExFreePoolWithTag(L, RKG_POOL_TAG);
  return TRUE;
}

// 记录路径打开一张已锁的页表：Token 查旁表，再核对 Va 仍映射到 Pa。返回 RKG_PG_PT_ST（见该类型的注释）。
// 成功时 M->Tab 可读写（旁表里的 MDL 建的系统映射），用完 RkgPgPtClose；锁本身另由 RkgPgPtUnlock 结束。
// 旁表项的字段（含 Map）一律在 Dev->PgPtLock 下读写；映射本身在锁外建、解（会分配系统 PTE，不在自旋锁里做）。
// 旁表项的生命周期靠"同一条令牌不会同时被执行与丢弃"：执行侧都在 Dev->PagingLock 之下（ddi.c 的分页包遍历、
// submit.c 的 RkgHwqRunPagingTable）；丢弃侧只有三处（各调用点的取舍见 2.9 节节首）——(a) ddi.c 的 Resubmission 跳过
// 就在同一条 PagingLock 之内；(b) submit.c 的
// RkgJobFree 释放系统上下文的命令表，而系统队列的执行（RkgHwqRunSystemSubmits → RkgHwqRunSystemQueue）与拆除
// （RkgHwqDrainQueue）都持 Dev->SysRunLock，那份副本只有持锁的这一条路径碰、执行完由同一处释放；(c) 设备停止之后的
// RkgPagingPtLocksDrain，此时没有提交在执行。所以同一条令牌不会一边被执行、一边被丢弃（执行过的令牌已经不在表里，
// 没执行过的只有丢弃方在碰）。
_IRQL_requires_max_(DISPATCH_LEVEL)
static RKG_PG_PT_ST
RkgPgPtOpen (_In_ PGPU_DEVICE Dev, _In_ ULONG64 Token, _In_opt_ const VOID *Va, _In_ ULONG64 Pa,
             _Out_ RKG_PG_PT_MAP *M, _Out_ ULONG64 *CurPa)
{
  RKG_PG_PTLOCK   *L = NULL;
  PLIST_ENTRY      E;
  KIRQL            Irql;
  PHYSICAL_ADDRESS Now;
  PVOID            Mapped;
  LONG             Nth;
  BOOLEAN          Busy = FALSE;

  M->Tab = NULL;
  M->Lock = NULL;
  *CurPa = 0;
  KeAcquireSpinLock(&Dev->PgPtLock, &Irql);
  for (E = Dev->PgPtList.Flink; E != &Dev->PgPtList; E = E->Flink) {
    RKG_PG_PTLOCK *C = CONTAINING_RECORD(E, RKG_PG_PTLOCK, Link);

    if (C->Token == Token) {
      // 同一令牌正被另一条路径打开：不能按已结束处理 —— 调用点会去解锁，那会把对方正在用的映射与 MDL 放掉，
      // 对方随即写到已释放的内存。只作废、不解锁，由持有者自己收尾。按上面的不变量这里不该到。
      Busy = (C->Map != NULL) ? TRUE : FALSE;
      L = Busy ? NULL : C;
      break;
    }
  }
  KeReleaseSpinLock(&Dev->PgPtLock, Irql);
  if (Busy) {
    Nth = InterlockedIncrement(&RkgPgPtBusy);
    GpuLog(Nth <= (LONG)RKG_PG_WARN_FIRST ? 'E' : 'D', "pg exec: lock token %llu is in use by another path (a record is being "
           "executed and dropped at the same time, which the per-token serialisation rules out): the record is dropped without "
           "ending the lock, the holder ends it (n=%ld)", Token, Nth);
    return RKG_PG_PT_BUSY;
  }
  if (L == NULL) {
    return RKG_PG_PT_FINISHED;
  }
  if (Va == NULL || !RkgPgKernelVa(Va)) {
    return RKG_PG_PT_GONE;
  }
  Now = MmGetPhysicalAddress((PVOID)Va);
  *CurPa = (ULONG64)Now.QuadPart;
  if (Pa == 0 || (Pa & (RKG_PAGE_SIZE - 1)) != 0 || *CurPa != Pa || L->Pa != Pa) {
    return RKG_PG_PT_GONE;
  }
  // 第二份映射的缓存属性。文档原文："The routine uses the CacheType parameter only if the pages that are described by
  //   the MDL do not already have a cache type associated with them. However, in nearly all cases, the pages already have
  //   an associated cache type, and this cache type is used by the new mapping. An exception to this rule is for pages that
  //   are allocated by MmAllocatePagesForMdl, which do not have a specific cache type associated with them. For such pages,
  //   the CacheType parameter determines the cache type of the mapping."
  //   [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/wdm/nf-wdm-mmmaplockedpagesspecifycache.md:92]
  // 页已有类型时请求值被忽略，新映射沿用 VidMm 那份映射的类型；落到例外（页没有类型）时请求值生效，所以请求
  //   MmWriteCombined：VidMm 的后备存储缺省就是写合并（docs/external/cpu-gpu-coherency.md 第 3.2 节），两份映射的属性
  //   一致，不形成属性不同的别名。同属性的两个 VA 互相一致，Arm ARM 原文 "If data accesses to different VAs are
  //   translated to the same PA with the same memory attributes, then the accesses are coherent"
  //   [参考: ext-src/arm-arm-ddi0487/DDI0487M_d_a-profile_architecture_reference_manual.pdf D8.18.1 第 D8-7876 页]。
  //   经这份映射：写前先对要写的那一段 RkgDcCleanRange + dsb（万一落到别名，按 B2.11 的规避办法防 VidMm 经写回映射
  //   留下的旧脏行），写完 dsb + RkgDcCleanRange + dsb（按 VA 的缓存维护作用在该 VA 换算到的物理地址上；序列与原文
  //   见 RkgPgExecUpdate）。不属于本驱动的页（进度栅栏页、CohFlush 选中的页）不建映射，不在此列。
  Mapped = MmMapLockedPagesSpecifyCache(L->Mdl, KernelMode, MmWriteCombined, NULL, FALSE, NormalPagePriority | MdlMappingNoExecute);
  if (Mapped == NULL) {
    Nth = InterlockedIncrement(&RkgPgPtMapFail);
    GpuLog(Nth <= (LONG)RKG_PG_WARN_FIRST ? 'E' : 'D', "pg exec: no system mapping for the locked page table pa %llx (%p): the record "
           "is dropped, nothing written (n=%ld)", Pa, Va, Nth);
    return RKG_PG_PT_NOMAP;
  }
  KeAcquireSpinLock(&Dev->PgPtLock, &Irql);
  L->Map = Mapped;
  KeReleaseSpinLock(&Dev->PgPtLock, Irql);
  M->Tab = (volatile ULONG64 *)Mapped;
  M->Lock = L;
  return RKG_PG_PT_OK;
}

// 关闭 RkgPgPtOpen 打开的表（立即路径没有锁，什么也不做）。锁由 RkgPgPtUnlock 结束。≤ DISPATCH。
// Map 的清除在 Dev->PgPtLock 下（与旁表的其他字段一致），MmUnmapLockedPages 放到锁外。
static VOID
RkgPgPtClose (_In_ PGPU_DEVICE Dev, _Inout_ RKG_PG_PT_MAP *M)
{
  RKG_PG_PTLOCK *L = M->Lock;
  PVOID          Tab = (PVOID)M->Tab;
  PMDL           Mdl = NULL;
  KIRQL          Irql;

  M->Lock = NULL;
  M->Tab = NULL;
  if (L == NULL || Tab == NULL) {
    return;                                          // 立即路径：没有锁、没有本驱动的映射
  }
  KeAcquireSpinLock(&Dev->PgPtLock, &Irql);
  if (L->Map == Tab) {
    L->Map = NULL;
    Mdl = L->Mdl;                                    // 在锁内取 MDL：解映射要在锁外做
  }
  KeReleaseSpinLock(&Dev->PgPtLock, Irql);
  if (Mdl != NULL) {
    MmUnmapLockedPages(Tab, Mdl);
  }
}

// 页表 CPU 地址此刻映射到的物理地址（0 = 不是页对齐的内核地址、或那个地址没有映射）。
// 锁之前观测一次、锁不住时再观测一次比对，用来核对"还是同一张表"（不解引用，只查 PTE）。
static ULONG64
RkgPgVaPa (_In_opt_ const VOID *Va)
{
  if (Va == NULL || !RkgPgKernelVa(Va) || ((ULONG_PTR)Va & (RKG_PAGE_SIZE - 1)) != 0) {
    return 0ull;
  }
  return (ULONG64)MmGetPhysicalAddress((PVOID)Va).QuadPart;
}

// 锁不住时的退路核对：Want 是锁之前观测到的物理地址，此刻再取一次必须相同（非 0、页对齐、同一页）。
static BOOLEAN
RkgPgPaStill (_In_opt_ const VOID *Va, _In_ ULONG64 Want)
{
  return (BOOLEAN)(Want != 0ull && RkgPgVaPa(Va) == Want);
}

// 记录尾（RKG_PG_RF_PT_PA）：Off = 尾在附加数据里的起点，N = 64 位字的个数（UPDATE 2、COPY 4）。没有尾或长度不够 →
// FALSE（数组全 0）。字的含义见第 2 节节首：PA 在前，锁令牌在后（COPY 是 目的PA、源PA、目的令牌、源令牌）。
static BOOLEAN
RkgPgRecTail (_In_ const RKG_PAGING_REC *Rec, _In_ ULONG64 Off, _In_ ULONG N, _Out_writes_(N) ULONG64 *Pa)
{
  ULONG i;

  for (i = 0; i < N; i++) {
    Pa[i] = 0;
  }
  if ((Rec->Flags & RKG_PG_RF_PT_PA) == 0 || Off > Rec->DataBytes || (ULONG64)Rec->DataBytes - Off < (ULONG64)N * sizeof(ULONG64)) {
    return FALSE;
  }
  RtlCopyMemory(Pa, (const UCHAR *)Rec->Pte + Off, (SIZE_T)N * sizeof(ULONG64));
  return TRUE;
}

// 记录因页表已撤而作废：计 bad，前 RKG_PG_WARN_FIRST 次 'W'，之后 'D'
static VOID
RkgPgPtGone (_In_ PGPU_DEVICE Dev, _In_z_ PCSTR What, _In_opt_ HANDLE hProcess, _In_ const VOID *Va, _In_ ULONG64 Pa, _In_ ULONG64 CurPa,
             _In_ ULONG Level, _In_ ULONG64 FirstVa, _In_ ULONG64 Start, _In_ ULONG64 Num)
{
  LONG Nth = InterlockedIncrement(&RkgPgPtGoneSeq);

  RkgDiagCountPg(Dev, RKG_PGC_BAD);
  GpuLog(Nth <= (LONG)RKG_PG_WARN_FIRST ? 'W' : 'D', "pg %s #%ld dropped: page table %p (pa %llx when queued) now maps pa %llx; VidMm "
         "took the CPU mapping away before this queued record ran (the page itself is still locked), nothing written (process %p "
         "level %u va %llx idx %llu n %llu)", What, Nth, Va, Pa, CurPa, hProcess, Level, FirstVa, Start, Num);
}

// 令牌已不在旁表里 = 这条记录已经结束（重复执行的记录、系统重提交的副本、复位后的重放）：作废、一项不写、计一个
// duplicate 并记一行 'D'（分页风暴时每次一行，级别已在 D）。
static VOID
RkgPgPtDuplicate (_In_z_ PCSTR What, _In_ ULONG64 Token, _In_opt_ HANDLE hProcess, _In_ const VOID *Va, _In_ ULONG Level,
                  _In_ ULONG64 Start, _In_ ULONG64 Num)
{
  LONG Nth = InterlockedIncrement(&RkgPgPtDup);

  GpuLog('D', "pg %s dropped: lock token %llu is already finished (duplicate record: re-executed, or a copy the OS resubmitted), "
         "nothing written (process %p pt %p level %u idx %llu n %llu, duplicate #%ld)", What, Token, hProcess, Va, Level, Start, Num, Nth);
}

// 执行时让该进程 VM 的 TLB 失效（vm.c RkgVmFlushRange），计 as_flush / as_flush_fail。
// 返返回 TLB 是否需要失效（VM 占着硬件上活的 AS）；*MustWait = 需要而没做成（mmuwait.h 的 RkgMmuPagingMustWait）：这个分页包
// 要压到复位之后再报完成。失败的日志：AS 命令这一次超时或清缓存超时记 'E'（vm.c 已写原因、请求复位）；MMU 已标记为
// 无响应而跳过（RKG_ST_MMU_SKIPPED）与 GPU 可能仍在运行而不能写硬件（RKG_ST_VM_TLB_STALE）的原因 vm.c 只写第一次，
// 这里记 'D'，只靠 as_flush_fail 计数。
static BOOLEAN
RkgPgAsFlush (_In_ PGPU_DEVICE Dev, _In_ PRKG_PROCESS P, _In_ ULONG64 Va, _In_ ULONG64 Size, _In_z_ PCSTR What,
              _Out_ PBOOLEAN MustWait)
{
  BOOLEAN  Flushed = FALSE;
  NTSTATUS St;

  *MustWait = FALSE;
  if (P->Vm == NULL) {
    return FALSE;
  }
  St = RkgVmFlushRange(P->Vm, Va, Size, &Flushed);
  if (Flushed) {
    RkgDiagCountPg(Dev, NT_SUCCESS(St) ? RKG_PGC_AS_FLUSH : RKG_PGC_AS_FLUSH_FAIL);
    *MustWait = (BOOLEAN)(RkgMmuPagingMustWait(1u, NT_SUCCESS(St) ? 1u : 0u) != 0);
    GpuLog((NT_SUCCESS(St) || St == RKG_ST_MMU_SKIPPED || St == RKG_ST_VM_TLB_STALE) ? 'D' : 'E',
           "pg %s: process %p vm %u AS%ld LOCK/UNLOCK [%llx, +%llx): "
           "0x%08x%s", What, P, P->Vm->Id, P->Vm->AsId, Va, Size, St,
           *MustWait ? " (TLB not invalidated: the paging fence waits for the GPU reset)" : "");
  }
  return Flushed;
}

// 执行 UPDATE_PAGE_TABLE 记录：（记录路径先经新映射对 [StartIndex, +Num) 做一次 DC 清理 → dsb）→ 逐项写表 + StartIndex*8
// （REPEAT：源只有 1 项，复制 Num 项）→ dsb → DC 清理 → dsb →（该进程 VM 占 AS 时）LOCK/UNLOCK。写与两次清理都经同一个
// 地址：记录路径是锁住的页的新映射，立即路径是 CpuVirtual。
//   预留项的改写：hProcess 是本驱动进程（执行时按 magic 复核）、Level == 1、该 2 MiB 落在本进程预留区、自管叶表齐时，
//     该项不按 VidMm 给的写，直接写 LPAE 表描述符 MCUPT_DESC_TABLE | 叶表 PA（不经 DXGK_PTE / RKG_DXGK_PTE_PA）；
//     非预留项照 VidMm 给的写。改写过的叶表在链接位数组里置位，计 resv_rewrite。
//   驱逐通知：记录带 RKG_PG_RF_NOTIFY_EVICTION 时（该表即将被驱逐）照样改写数据（预留项只能指向自管叶表），但不置位，
//     反而清掉覆盖区涉及的位（生成时已清，这里按执行顺序再清一次，避免更早生成、更晚执行的记录把位又置上）。
//   静默回收的识别：不带 NotifyEviction 的 Level ≥ 2 写入，范围盖住预留区首/尾字节在本级的项
//     （idx = (va >> (12 + 9×Level)) & 0x1ff）且写入值无效，说明 VidMm 静默回收了装预留项的上级表。下标按 9 位取模，
//     每 512 GiB 各有一张 level-2 表，因此先核这条记录写的是覆盖预留区的那一张（resvlink.h 的 RkgResvLinkSameTable，
//     按 FirstPteVirtualAddress 的高位判）；不是时照 VidMm 给的写，不接回、不脱链。按级处理：
//     * Level == 2 且本进程有自管 level-1 表（KmdL1Pa != 0，含"整段预留区落在一张 level-1 表里"的前提——分配时已核）→
//       该项不按 VidMm 给的写，改写 MCUPT_DESC_TABLE | KmdL1Pa（128 项 CreateProcess 已预填、此后不变），链接位全置，
//       计 resv_relink_l2——预留区经自管 level-1 表保持可达，不脱链、不惊动组。原值已是本文件写的描述符且链接位全置 =
//       记录重放或幂等重跑，只 'D' 不计数；原值相同而链接位不全 = level-3 项曾脱链、VidMm 复用了这张 level-2 表页重建，
//       仍然全置并计数。VidMm 给的项 Valid = 1（它自己建了 level-1 表）→ 照原样写，交给预留项改写改它那张（自底向上，
//       预留项改写在该表初始化时已完成，才轮到 level-2 项）。KmdL1Pa == 0（跨界或分配失败）→ 退回 Level 3 同款脱链。
//     * Level == 3（VidMm 释放 level-2 表本身 = 该进程第一个 512 GiB 里用户映射一个不剩，整树拆除）→ 按驱逐通知同效脱链：
//       写表之前清全部链接位、RkgPgEvictHook(Unlinked = TRUE) 挂起槽上的空闲组（预留区这时仍可达，固件写回不出错），
//       写表之后 resv_unlink++、'I'。根级接回不做：这时唯一能接回预留区的上级项是根表第 0 项，为它再造一整条自管
//       level-2 → level-1 链不值得。
//     链接位已全清时（建表期的全无效写入、或从未链接）只 'D' 不计数。带 NotifyEviction 的同形写入生成时已处理，这里跳过。
//     立即路径与记录路径都过这里。判定在 resvlink.h 的 RkgResvLinkDecide。
//     * Level == 3 把该项写成有效而链接位不全：根表重建完、预留区仍没链上（level-2 项没经 UPDATE 改写），只打 'W'（限频）。
//   整条预留区（128 项）改写时链接位仍全置：有自管 level-1 表时这是接回之后的常态（VidMm 换了张新 level-1 表、预留项
//     改写重新写一遍，链条经自管 level-1 表一直没断），'D' 注记；KmdL1Pa == 0 时才当"之前的静默释放没被识别（或记录重放）"
//     打 'W'。计数都并入 resv_rewrite，不另加计数。
//   锁：本路径不拿 RKG_LOCK——叶表 PA 在 CreateProcess 后只读，链接位是原子量；AS 分支由 vm.c 拿 HwGate/AsLock。
//   进程已不在（hProcess 非 NULL 但不在活进程表里，RkgPgProcLive）：记录路径（Queued）作废这条记录、一项不写；立即路径
//     跳过预留项改写、驱逐通知与 AS 刷新，其余按原样写。两者都计 proc_gone + 日志。
//   页表的访问：Queued = 记录路径，PtPa/PtToken 是生成时取的页表物理地址与锁令牌，经 RkgPgPtOpen 按令牌查旁表并核对；
//     令牌已结束（重复执行的副本）→ 作废，表已撤 → 作废，两条都结束这把锁；立即路径（Queued = FALSE）在 DDI 里，
//     直接用 CpuVirtual、没有令牌。理由见本节节首。
static NTSTATUS
RkgPgExecUpdate (_In_ PGPU_DEVICE Dev, _In_ const RKG_PAGING_REC *Hdr, _In_reads_opt_(_Inexpressible_(Num)) const DXGK_PTE *Ptes,
                 _In_ BOOLEAN Queued, _In_ ULONG64 PtPa, _In_ ULONG64 PtToken)
{
  volatile ULONG64 *Dst;
  RKG_PG_PT_MAP     Pt;
  ULONG64           CurPa = 0;
  PRKG_PROCESS      P;
  ULONG64           Desc;
  ULONG64           Cov;
  ULONG64           Va;
  ULONG             BadCount = 0;
  ULONG             Rewritten = 0;
  ULONG             SlotFirst = 0;
  ULONG             SlotLast = 0;
  ULONG             RwFirst = MAXULONG;              // 本条改写到的叶表下标范围
  ULONG             RwLast = 0;
  ULONG             i;
  LONG              Nth;
  CHAR              Lv;
  BOOLEAN           Repeat = (Hdr->Flags & RKG_PRF_REPEAT) ? TRUE : FALSE;
  BOOLEAN           Evict = (Hdr->Flags & RKG_PG_RF_NOTIFY_EVICTION) ? TRUE : FALSE;
  BOOLEAN           InResv = FALSE;
  RKG_RESV_LINK_ACT Act = RKG_RL_NONE;               // Level ≥ 2 的静默释放 / 接回判定（resvlink.h）
  ULONG             ActIdx = 0;                      // 盖住预留区的那一项的下标（日志；接回时也是改写的那一项）
  ULONG64           KmdL1Desc = 0;                   // 指向本进程自管 level-1 表的表描述符（KmdL1Pa == 0 时不用）
  BOOLEAN           StillLinked = FALSE;             // 整条预留区改写时 128 个链接位仍全置（口径见函数注释）
  BOOLEAN           MustWait = FALSE;                // TLB 失效没做成：返返回 RKG_PG_ST_WAIT_RESET（见 wddmif.h）
  BOOLEAN           Leaves;
  BOOLEAN           Bad;
  RKG_PG_PT_ST      PtSt;

  if (Hdr->Num == 0) {
    (VOID)RkgPgPtUnlock(Dev, PtToken);               // 记录路径：这条结束了（立即路径令牌为 0，什么都不做）
    return STATUS_SUCCESS;
  }
  if (Ptes == NULL || !RkgPgKernelVa(Hdr->CpuVirtual) || Hdr->Level >= RKG_PG_LEVELS ||
      Hdr->StartIndex >= RKG_PG_PT_ENTRIES || Hdr->Num > RKG_PG_PT_ENTRIES - Hdr->StartIndex) {
    RkgDiagCountPg(Dev, RKG_PGC_BAD);
    Lv = RkgPgExecErrLevel(&Nth);
    GpuLog(Lv, "pg update rejected: pt %p idx %llu n %llu level %u ptes %p (nothing written; error line %ld)",
           Hdr->CpuVirtual, Hdr->StartIndex, Hdr->Num, Hdr->Level, Ptes, Nth);
    (VOID)RkgPgPtUnlock(Dev, PtToken);
    return STATUS_INVALID_PARAMETER;
  }
  Cov = RkgPgCoverage(Hdr->Level);
  P = RkgPgProcLive(Dev, Hdr->hProcess);
  if (P == NULL && Hdr->hProcess != NULL) {
    Nth = RkgDiagCountPg(Dev, RKG_PGC_PROC_GONE);
    GpuLog(Nth <= (LONG)RKG_PG_WARN_FIRST ? 'W' : 'D', "pg update #%ld: process %p is gone (DestroyProcess or not ours); %s "
           "(level %u va %llx n %llu)", Nth, Hdr->hProcess,
           Queued ? "queued record dropped, nothing written (its page tables are no longer used and VidMm may free them)"
                  : "written as given, reservation rewrite / AS flush skipped", Hdr->Level, Hdr->FirstPteVirtualAddress, Hdr->Num);
    if (Queued) {
      (VOID)RkgPgPtUnlock(Dev, PtToken);
      return STATUS_SUCCESS;
    }
  }
  if (Queued) {
    PtSt = RkgPgPtOpen(Dev, PtToken, Hdr->CpuVirtual, PtPa, &Pt, &CurPa);
    if (PtSt != RKG_PG_PT_OK) {
      if (PtSt == RKG_PG_PT_FINISHED) {
        RkgPgPtDuplicate("update", PtToken, Hdr->hProcess, Hdr->CpuVirtual, Hdr->Level, Hdr->StartIndex, Hdr->Num);
      } else if (PtSt == RKG_PG_PT_GONE) {
        RkgPgPtGone(Dev, "update", Hdr->hProcess, Hdr->CpuVirtual, PtPa, CurPa, Hdr->Level, Hdr->FirstPteVirtualAddress,
                    Hdr->StartIndex, Hdr->Num);
      }
      if (PtSt != RKG_PG_PT_BUSY) {
        (VOID)RkgPgPtUnlock(Dev, PtToken);           // NOMAP 已在 RkgPgPtOpen 里记过原因，这里只结束锁
      }                                              // BUSY：令牌在另一条路径手里，锁由它结束，这里不能解
      return STATUS_SUCCESS;
    }
    // 写前清理（经新映射、在读写这一段之前）→ dsb。设计上新映射与 VidMm 的映射同属性（RkgPgPtOpen），不形成别名；这一步
    //   防的是落到例外：页没有关联的缓存类型（MmAllocatePagesForMdl 一类），VidMm 又经写回映射写过它（建表时初始化），
    //   CPU 缓存里可能留着这一段的脏行。Arm ARM 原文："Bytes written without the Write-Back cacheable attribute within
    //   the same Write-Back granule as bytes written with the Write-Back cacheable attribute might have their values
    //   reverted to the old values as a result of cache Write-Back." 规避办法第 1 条："Before writing to a cacheable
    //   Location not using the Write-Back attribute, software must invalidate, or clean, a Location from the caches if
    //   any agent might have written to the Location with the Write-Back attribute."（同页："A clean and invalidate
    //   instruction can be used instead of a clean instruction"）
    //   [参考: ext-src/arm-arm-ddi0487/DDI0487M_d_a-profile_architecture_reference_manual.pdf B2.11 第 B2-331、B2-332 页]
    //   （机制同 ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_gem.c:93-108）。页本来就有类型时这一次
    //   只是多余、无害。按 VA 的维护："operates on the caches regardless of the memory type and cacheability attributes"
    //   [参考: 同上 D7.5.9.14 第 D7-7666 页]，"the effect of that cache maintenance is visible to all VA or IPA aliases
    //   of that physical memory location" [参考: 同上 D8.18.1 第 D8-7876 页]——所以一律用新映射的地址，不用保存的
    //   CpuVirtual（那个地址可能已撤）。之后的 dsb：数据缓存指令 "Can execute in any order relative to loads or stores
    //   that access any address with the Device memory attribute, or with Normal memory with Inner Non-cacheable attribute
    //   unless a DMB or DSB is executed between the instructions" [参考: 同上 D7.5.10 第 D7-7667 页]，新映射是写合并
    //   （Normal Non-cacheable），没有屏障时清理可能排到写之后。
    RkgDcCleanRange(Dev, (PVOID)(Pt.Tab + Hdr->StartIndex), (SIZE_T)Hdr->Num * sizeof(ULONG64));
    GpuBarrier();
  } else {
    Pt.Tab = (volatile ULONG64 *)Hdr->CpuVirtual;     // 立即路径：DDI 调用期间地址有效，不锁页
    Pt.Lock = NULL;
  }
  if (P != NULL && Hdr->Level >= 1) {
    InResv = RkgPgResvSlots(P, Hdr->FirstPteVirtualAddress, Hdr->FirstPteVirtualAddress + Hdr->Num * Cov, &SlotFirst, &SlotLast);
  }
  Leaves = (BOOLEAN)(InResv && Hdr->Level == 1 && P->LeafCount == RKG_RESV_LEAVES);
  if (Leaves && ((Hdr->FirstPteVirtualAddress >> (12u + 9u * Hdr->Level)) & (RKG_PG_PT_ENTRIES - 1)) != Hdr->StartIndex) {
    // 【推断】防御：改写按 FirstPteVirtualAddress 定位预留项；它与 StartIndex 对不上（VA 在本级表内的下标 ≠ 起始号）时不知道该改哪几项，
    // 宁可不改（预留项保持 VidMm 给的无效值、链接位不置位）也不把自管叶表挂到别的 2 MiB 上
    Leaves = FALSE;
    RkgDiagCountPg(Dev, RKG_PGC_BAD);
    Lv = RkgPgExecErrLevel(&Nth);
    GpuLog(Lv, "pg update: level-1 pt %p idx %llu does not match va %llx; reservation rewrite skipped for process %p "
           "(error line %ld)", Hdr->CpuVirtual, Hdr->StartIndex, Hdr->FirstPteVirtualAddress, P, Nth);
  }
  // 静默释放识别：Level ≥ 2 的写入盖住预留区首、尾字节在本级的项（首 ≠ 尾只发生在预留区跨本级覆盖边界时）且源 PTE 无效
  // → VidMm 悄悄回收了装预留项的上级表。Level 2 且有自管 level-1 表 → 接回；Level 3（或该表缺席）→ 脱链；Level 3 写成
  // 有效而链接位不全 → 只记。事实在写表前取（原值、链接位），判定见 RkgResvLinkDecide；带 NotifyEviction 的记录生成时
  // 已处理，判定返回 NONE。立即路径与记录路径都过这里。
  if (P != NULL && P->ResvSize != 0 && Hdr->Level >= 2) {
    RKG_RESV_LINK_IN In;
    uint32_t         Kf;
    uint32_t         Kl;
    uint32_t         k;

    RtlZeroMemory(&In, sizeof(In));
    In.Level = Hdr->Level;
    In.Evict = Evict ? 1u : 0u;
    In.HasLeaves = (P->LeafCount == RKG_RESV_LEAVES) ? 1u : 0u;
    In.HasKmdL1 = (P->KmdL1Pa != 0) ? 1u : 0u;
    In.LinkedAll = RkgProcessResvLinked((HANDLE)P) ? 1u : 0u;
    In.LinkedAny = (RkgPgLinkedCount(P) != 0) ? 1u : 0u;
    RkgResvLinkIdx(Hdr->Level, P->ResvStart, P->ResvSize, &Kf, &Kl);
    for (k = Kf; k <= Kl; k++) {
      if (k < Hdr->StartIndex || k - Hdr->StartIndex >= Hdr->Num) {
        continue;
      }
      if (!In.Covered) {
        In.Covered = 1u;
        ActIdx = k;
      }
      if (!(Repeat ? Ptes[0].Valid : Ptes[k - Hdr->StartIndex].Valid)) {
        In.Invalid = 1u;
        ActIdx = k;
        break;
      }
    }
    if (In.HasKmdL1) {
      KmdL1Desc = MCUPT_DESC_TABLE | (P->KmdL1Pa & MCUPT_PA_MASK);
      // 写之前的原值：重放与"复用的表页"都是我们上次写的指针，区别只在链接位（RkgResvLinkDecide）
      In.OldIsKmdL1 = (In.Invalid && Pt.Tab[ActIdx] == KmdL1Desc) ? 1u : 0u;
    }
    if (RkgResvLinkSameTable(Hdr->Level, Hdr->FirstPteVirtualAddress, P->ResvStart)) {
      Act = RkgResvLinkDecide(&In);
    } else if (In.Covered) {
      // 下标对得上，但这张表不覆盖预留区（别的 512 GiB 的 level-2 表）：不接回、不脱链，照 VidMm 给的写。
      // 前 RKG_PG_LOG_FIRST 次写出地址，之后只在调试级别写
      Nth = InterlockedIncrement(&RkgPgResvOtherTableSeq);
      GpuLog(Nth <= (LONG)RKG_PG_LOG_FIRST ? 'I' : 'D', "pg update #%ld: process %p level-%u pt %p idx %u va %llx is not the table "
             "that covers the reservation at %llx: written as given, reservation link state unchanged", Nth, P, Hdr->Level,
             Hdr->CpuVirtual, ActIdx, Hdr->FirstPteVirtualAddress, P->ResvStart);
    }
  }
  if (RkgResvUnlinkFirst(Act)) {
    // 脱链先处理组、后写表：CSG SUSPEND 时固件把 CS 现场（tiler 堆上下文在预留区里）写回该 VM，先写无效项的话写回
    // 落在已不可达的地址上，MMU 报根级页错误（开发板实测 0x2110c0 等）。先清链接位，绑槽步骤从这时起不再绑该进程的组；
    // 再由驱逐钩子把槽上的空闲组挂起离槽，这时预留区仍可达。
    RkgPgLinkSet(P, 0, RKG_RESV_LEAVES - 1, FALSE);
    RkgPgEvictHook(P, TRUE);
  }
  // 诊断开关 CohFlushOnMap（缺省关）：叶级项指向的页在写表之前清一次 CPU 缓存 —— 归自留区的页真做（KeFlushIoBuffers，
  // 页已锁、有 VA），其余只计数。GPU 经这些项首次访问之前，自留区那些页的旧脏行已写回。
  if (Hdr->Level == 0 && !Repeat && RkgEng(Dev)->CohFlushOnMap != 0) {
    RkgPgCohFlush(Dev, Hdr, Ptes);
  }
  Dst = Pt.Tab + Hdr->StartIndex;
  for (i = 0; i < (ULONG)Hdr->Num; i++) {
    if (Leaves) {
      Va = Hdr->FirstPteVirtualAddress + (ULONG64)i * Cov;
      if (Va >= P->ResvStart && Va - P->ResvStart < P->ResvSize) {
        ULONG Slot = (ULONG)((Va - P->ResvStart) / RKG_RESV_LEAF_SPAN);

        Dst[i] = MCUPT_DESC_TABLE | (P->LeafPa[Slot] & MCUPT_PA_MASK);   // 指向本进程自管叶表的表描述符
        RwFirst = min(RwFirst, Slot);
        RwLast = max(RwLast, Slot);
        Rewritten++;
        continue;
      }
    }
    if (RkgResvLinkIsRelink(Act) && (ULONG64)Hdr->StartIndex + i == ActIdx) {
      Dst[i] = KmdL1Desc;                              // 指向本进程自管的 level-1 表（预填 128 项）
      continue;
    }
    Desc = RkgPteFromDxgk(Dev, Repeat ? &Ptes[0] : &Ptes[i], Hdr->Level, Hdr->DriverProtection, &Bad);
    if (Bad) {
      BadCount++;
    }
    Dst[i] = Desc;                                   // 8 对齐的 64 位 volatile 写（mcupt.h 写入约定）
  }
  GpuBarrier();                                      // dsb sy：页表写先于 DC 维护与之后的 AS 命令
  RkgDcCleanRange(Dev, (PVOID)Dst, (SIZE_T)Hdr->Num * sizeof(ULONG64));
  // 维护后再 dsb：Arm ARM 原文 "A cache maintenance instruction can complete at any time after it is executed, but is only
  //   guaranteed to be complete, and its effects visible to other observers, following a DSB instruction executed by the PE
  //   that executed the cache maintenance instruction."
  //   [参考: ext-src/arm-arm-ddi0487/DDI0487M_d_a-profile_architecture_reference_manual.pdf D7.5.10 第 D7-7667 页]
  //   （mesa 的 ext-src/mesa-main/src/util/cache_ops_aarch64.c:188-198 同此）。VM 不占 AS 时下面不发 AS 命令，这颗 CPU 在
  //   推进栅栏之前就没有别的 DSB 了。立即路径同样做。
  GpuBarrier();
  RkgDiagAddPg(Dev, RKG_PGC_PTE_WRITTEN, (LONG)Hdr->Num);
  if (BadCount != 0) {
    RkgDiagCountPg(Dev, RKG_PGC_BAD);
    Lv = RkgPgExecErrLevel(&Nth);
    GpuLog(Lv, "pg update: %u of %llu entries unsupported/out of range, written as invalid (pt %p idx %llu level %u; "
           "error line %ld)", BadCount, Hdr->Num, Hdr->CpuVirtual, Hdr->StartIndex, Hdr->Level, Nth);
  }
  if (Evict && InResv) {
    RkgPgLinkSet(P, SlotFirst, SlotLast, FALSE);     // 执行顺序上再清一次（生成时已清，生成时还调过驱逐钩子）
  } else if (Rewritten != 0) {
    StillLinked = (BOOLEAN)(RwFirst == 0 && RwLast == RKG_RESV_LEAVES - 1 && RkgProcessResvLinked((HANDLE)P));
    RkgPgLinkSet(P, RwFirst, RwLast, TRUE);          // 这些叶表的上级项已链接（改写是连续区间：一条记录的项连续）
  }
  if (Rewritten != 0) {
    Nth = RkgDiagCountPg(Dev, RKG_PGC_RESV_REWRITE);
    GpuLog(Nth <= (LONG)RKG_PG_LOG_FIRST ? 'I' : 'D', "pg resv rewrite #%ld: process %p level-1 pt %p idx %llu: %u reserved entries -> "
           "KMD leaf tables (slots %u..%u, linked %u/%u%s)", Nth, P, Hdr->CpuVirtual, Hdr->StartIndex, Rewritten, RwFirst, RwLast,
           RkgPgLinkedCount(P), RKG_RESV_LEAVES, Evict ? ", eviction pending: not marked linked" : "");
    if (StillLinked) {
      if (P->KmdL1Pa != 0) {
        // 有自管 level-1 表时的常态：接回已把位全置（或链条本就经自管 level-1 表），VidMm 换了张新 level-1 表、预留项改写
        // 重新写 128 项；预留区从未断过，不是漏识别的释放
        GpuLog('D', "pg resv rewrite: process %p slots %u..%u already marked linked via the KMD level-1 table (normal after the "
               "level-2 relink); rewritten", P, RwFirst, RwLast);
      } else {
        // 整条预留区改写时链接位仍全置 = 之前那次静默释放没被识别（或记录重放把旧记录又执行了一遍）；计数并入上面的
        // resv_rewrite，不另加字段
        GpuLog('W', "pg resv rewrite while still marked linked: process %p (pid %p) slots %u..%u already linked (a silent free of the "
               "level-1 table went undetected, or a paging record replay): relinked", P, P->Pid, RwFirst, RwLast);
      }
    }
  }
  switch (Act) {
  case RKG_RL_RELINK:
    // 预留区经自管 level-1 表重新可达——链接位全置（驱逐通知清过的也恢复；链接位全置是绑槽判据的前提）
    RkgPgLinkSet(P, 0, RKG_RESV_LEAVES - 1, TRUE);
    Nth = RkgDiagCountPg(Dev, RKG_PGC_RESV_RELINK_L2);
    GpuLog(Nth <= (LONG)RKG_PG_LOG_FIRST ? 'I' : 'D', "pg resv relink l2 #%ld: process %p (pid %p) level-2 idx %u set invalid by "
           "VidMm (level-1 table silently freed, no NotifyEviction): entry rewritten to the KMD level-1 table pa %llx, "
           "reservation stays linked (%u/%u)", Nth, P, P->Pid, ActIdx, P->KmdL1Pa, RkgPgLinkedCount(P), RKG_RESV_LEAVES);
    break;
  case RKG_RL_RELINK_REUSED:
    // Level 3 脱链之后 VidMm 复用同一张 level-2 表页重建：项里还是上次写的自管 level-1 表指针，但位已被脱链清掉，要重新置上。
    // 同一个计数：对绑槽来说与首次接回是一回事
    RkgPgLinkSet(P, 0, RKG_RESV_LEAVES - 1, TRUE);
    Nth = RkgDiagCountPg(Dev, RKG_PGC_RESV_RELINK_L2);
    GpuLog(Nth <= (LONG)RKG_PG_LOG_FIRST ? 'I' : 'D', "pg resv relink l2 #%ld: process %p (pid %p) level-2 idx %u set invalid by "
           "VidMm while the reservation was unlinked; the entry still held the KMD level-1 pointer pa %llx (level-2 table page "
           "reused after the unlink): reservation relinked (%u/%u)", Nth, P, P->Pid, ActIdx, P->KmdL1Pa, RkgPgLinkedCount(P),
           RKG_RESV_LEAVES);
    break;
  case RKG_RL_RELINK_REPLAY:
    GpuLog('D', "pg resv relink l2: process %p level-2 idx %u already points at the KMD level-1 table and the reservation is "
           "linked (record replay); not counted", P, ActIdx);
    break;
  case RKG_RL_UNLINK:
    // 按驱逐通知同效脱链——被释放的 level-2 表装着通向预留区的整条链（Level 3）。每次进程退出都会走到这里，是常规收尾，
    // 日志记 'I'。链接位与槽上的组已在写表之前处理（RkgResvUnlinkFirst），这里只计数、记日志
    RkgDiagCountPg(Dev, RKG_PGC_RESV_UNLINK);
    GpuLog('I', "pg resv unlink: proc %p (pid %p) level %u idx %u set invalid by VidMm (level-2 table freed = no user mapping left "
           "in the first 512 GiB, silent, no NotifyEviction): reservation unlinked (groups on CSG slots were handled before the "
           "entry was written)", P, P->Pid, Hdr->Level, ActIdx);
    break;
  case RKG_RL_UNLINK_NOOP:
    // 链接位已全清：建表期 InitialUpdate 的全无效写入、或从未链接——不是脱链，只留证据（同一拆除的后续级在 Level 2 已被
    // relink 接回，位是全置的，lvl 3 会走上面那条）
    GpuLog('D', "pg resv unlink: proc %p level %u idx %u set invalid by VidMm; reservation already unlinked (table setup, "
           "or never linked), nothing to do", P, Hdr->Level, ActIdx);
    break;
  case RKG_RL_ROOT_UNLINKED:
    // 根表项重建了，预留区所在的 level-2 项却没经 UPDATE 写过（或写成了有效但 level-1 没改写）：链接位不全，无法绑槽。
    // 这里只有 level-2 表的物理地址，不去读它、不改位，只把现场写出来
    Nth = InterlockedIncrement(&RkgPgRootUnlinkedSeq);
    GpuLog(Nth <= (LONG)RKG_PG_WARN_FIRST ? 'W' : 'D', "pg resv root rebuilt but reservation unlinked: proc %p (pid %p) level 3 idx %u "
           "written valid while %u/%u leaf tables are linked (the level-2 entry over the reservation was not rewritten through "
           "UPDATE_PAGE_TABLE); groups of this process cannot bind (n=%ld)", P, P->Pid, ActIdx, RkgPgLinkedCount(P),
           RKG_RESV_LEAVES, Nth);
    break;
  default:
    break;
  }
  // 根级（Level 3）记录执行完（表已写满、dsb、DC 清理）才把目标表当该进程的根表：生成时观察会让 TRANSTAB 指向还没写的表。
  // RootPaSeen 在这里记；SetRootPageTable 没给过根表（RootFromDdi = 0）时经 RkgVmSetRoot 落到 Vm->RootPa（已占 AS 时顺带
  // TRANSTAB + UPDATE）。锁序：PagingLock（或立即路径的 BuildPagingBuffer 线程）→ HwGate 共享 → AsLock。
  if (P != NULL && Hdr->Level == RKG_PG_LEVELS - 1) {
    PHYSICAL_ADDRESS RootPa;
    BOOLEAN          AsUpd = FALSE;

    // 记录路径用生成时取的物理地址（RkgPgPtOpen 已核过 CPU 地址仍映射到它）；立即路径在 DDI 里现取
    RootPa.QuadPart = Queued ? (LONGLONG)PtPa : MmGetPhysicalAddress(Hdr->CpuVirtual).QuadPart;
    if (RootPa.QuadPart != 0 && (ULONG64)RootPa.QuadPart != P->RootPaSeen) {
      GpuLog('I', "pg root: process %p root table executed at pa %llx (was %llx; vm %u root %llx from %s)", P,
             (ULONG64)RootPa.QuadPart, P->RootPaSeen, (P->Vm != NULL) ? P->Vm->Id : 0, (P->Vm != NULL) ? P->Vm->RootPa : 0ull,
             (P->Vm != NULL && P->Vm->RootFromDdi) ? "SetRootPageTable" : "lvl-3 UPDATE");
      P->RootPaSeen = (ULONG64)RootPa.QuadPart;
    }
    if (RootPa.QuadPart != 0 && P->Vm != NULL && !P->Vm->RootFromDdi && P->Vm->RootPa != (ULONG64)RootPa.QuadPart) {
      RkgVmSetRoot(P->Vm, (ULONG64)RootPa.QuadPart, RKG_PG_PT_ENTRIES, FALSE, &AsUpd);
      if (AsUpd) {
        RkgDiagCountPg(Dev, RKG_PGC_ROOT_AS_UPDATE);
      }
    }
  }
  // 映射变更表（页错误的归属行按它查）：叶级记录写完表之后记一条。第一项有效是映射、无效是解除；分配序号是生成时取的。
  //   执行路径都在 PASSIVE（记录路径在 PagingLock 下，立即路径在 BuildPagingBuffer 线程），表锁是只保护这张表的自旋锁，
  //   持它时不取别的锁（vm.c 的 RkgVmMapHistNote）。
  if (P != NULL && P->Vm != NULL && Hdr->Level == 0) {
    RkgVmMapHistNote(P->Vm, Hdr->FirstPteVirtualAddress, Hdr->Num * Cov, (BOOLEAN)(Ptes[0].Valid != 0), Hdr->AllocSeq);
  }
  if (P != NULL) {
    if (!RkgPgAsFlush(Dev, P, Hdr->FirstPteVirtualAddress, Hdr->Num * Cov, "update", &MustWait) &&
        (Hdr->Flags & RKG_PRF_NEED_AS_FLUSH)) {
      GpuLog('D', "pg update: process %p had an AS at build time but not at execution (decided at execution)", P);
    }
  }
  // VID-MMU-SHAD：表已经写完（dsb 与 DC 清理也做过），把本条记录同步进该进程的影子页表。给出的是整张目标表与
  //   起始下标，影子按 StartIndex 取刚写进去的原值（含预留区改写），借用的页表地址（Pt.Tab）不出这条记录；最后一个参数
  //   只进日志。
  if (P != NULL) {
    RkgVidShadHook(Dev, P, RKG_POP_UPDATE_PAGE_TABLE, Hdr->FirstPteVirtualAddress, (UINT32)Hdr->Num, Hdr->Level,
                   Pt.Tab, (UINT32)Hdr->StartIndex, NULL, (const VOID *)Hdr->CpuVirtual);
  }
  if (Queued) {
    RkgPgPtClose(Dev, &Pt);                         // 先解映射，再结束这把锁（顺序反了会用到已释放的 MDL）
    (VOID)RkgPgPtUnlock(Dev, PtToken);
  }
  return MustWait ? RKG_PG_ST_WAIT_RESET : STATUS_SUCCESS;
}

// COPY_PAGE_TABLE_ENTRIES：（记录路径先经新映射对源段与目的段各做一次 DC 清理 → dsb）→ 逐项从源页表拷到目的页表 → dsb →
// DC 清理目的区 → dsb。
// Src/DstPageTableAddress 在 CPU_VIRTUAL 更新模式下按 CPU VA 解释（DXGK_BUILDPAGINGBUFFER_COPY_RANGE 字段类型是
// D3DGPU_VIRTUAL_ADDRESS，文档按更新模式解释；不是内核 VA 就拒绝，不解引用）[推断]。
// 这条记录不带进程：DXGK_BUILDPAGINGBUFFER_COPY_RANGE 没有 hProcess [SDK: shared/d3dkmddi.h]，目的表属于
// 哪个进程定位不到，因此按"影响全部进程"处理：影子页表对全部进程清空（RkgVidShadHook 的 P = NULL）。
// 两张表的访问同 UPDATE（本节节首）：Queued = 记录路径，Pa[0]/Pa[1] 与 Tok[0]/Tok[1] 是生成时取的目的表 / 源表的物理
// 地址与锁令牌，任一张的令牌已结束或已撤 → 作废（两张的锁都结束）；立即路径直接用两个 CPU 地址。
static NTSTATUS
RkgPgExecCopy (_In_ PGPU_DEVICE Dev, _In_ const RKG_PAGING_REC *Hdr, _In_ BOOLEAN Queued, _In_reads_(2) const ULONG64 *Pa,
               _In_reads_(2) const ULONG64 *Tok)
{
  volatile ULONG64 *Dst;
  volatile ULONG64 *Src;
  RKG_PG_PT_MAP     DstPt;
  RKG_PG_PT_MAP     SrcPt;
  ULONG64           CurPa = 0;
  ULONG64           SrcStart = Hdr->DriverProtection;
  const VOID       *SrcVa = (const VOID *)(ULONG_PTR)Hdr->FirstPteVirtualAddress;
  ULONG             i;
  LONG              Nth;
  CHAR              Lv;
  RKG_PG_PT_ST      PtSt;

  if (Hdr->Num == 0) {
    (VOID)RkgPgPtUnlock(Dev, Tok[0]);                 // 记录路径：两张表的锁都结束（立即路径令牌为 0）
    (VOID)RkgPgPtUnlock(Dev, Tok[1]);
    return STATUS_SUCCESS;
  }
  if (!RkgPgKernelVa(Hdr->CpuVirtual) || !RkgPgKernelVa(SrcVa) ||
      Hdr->StartIndex >= RKG_PG_PT_ENTRIES || Hdr->Num > RKG_PG_PT_ENTRIES - Hdr->StartIndex ||
      SrcStart >= RKG_PG_PT_ENTRIES || Hdr->Num > RKG_PG_PT_ENTRIES - SrcStart) {
    RkgDiagCountPg(Dev, RKG_PGC_BAD);
    Lv = RkgPgExecErrLevel(&Nth);
    GpuLog(Lv, "pg copy rejected: dst %p[%llu] src %p[%llu] n %llu (nothing written; error line %ld)", Hdr->CpuVirtual,
           Hdr->StartIndex, SrcVa, SrcStart, Hdr->Num, Nth);
    (VOID)RkgPgPtUnlock(Dev, Tok[0]);
    (VOID)RkgPgPtUnlock(Dev, Tok[1]);
    return STATUS_INVALID_PARAMETER;
  }
  if (Queued) {
    PtSt = RkgPgPtOpen(Dev, Tok[0], Hdr->CpuVirtual, Pa[0], &DstPt, &CurPa);
    if (PtSt != RKG_PG_PT_OK) {
      if (PtSt == RKG_PG_PT_FINISHED) {
        RkgPgPtDuplicate("copy (destination)", Tok[0], NULL, Hdr->CpuVirtual, 0u, Hdr->StartIndex, Hdr->Num);
      } else if (PtSt == RKG_PG_PT_GONE) {
        RkgPgPtGone(Dev, "copy (destination)", NULL, Hdr->CpuVirtual, Pa[0], CurPa, 0u, 0ull, Hdr->StartIndex, Hdr->Num);
      }
      if (PtSt != RKG_PG_PT_BUSY) {
        (VOID)RkgPgPtUnlock(Dev, Tok[0]);            // BUSY：目的表那把锁在另一条路径手里，由它结束
      }
      (VOID)RkgPgPtUnlock(Dev, Tok[1]);              // 源表这段没用上，照常结束
      return STATUS_SUCCESS;
    }
    PtSt = RkgPgPtOpen(Dev, Tok[1], SrcVa, Pa[1], &SrcPt, &CurPa);
    if (PtSt != RKG_PG_PT_OK) {
      if (PtSt == RKG_PG_PT_FINISHED) {
        RkgPgPtDuplicate("copy (source)", Tok[1], NULL, SrcVa, 0u, SrcStart, Hdr->Num);
      } else if (PtSt == RKG_PG_PT_GONE) {
        RkgPgPtGone(Dev, "copy (source)", NULL, SrcVa, Pa[1], CurPa, 0u, 0ull, SrcStart, Hdr->Num);
      }
      RkgPgPtClose(Dev, &DstPt);
      (VOID)RkgPgPtUnlock(Dev, Tok[0]);              // 目的表这段没用上，照常结束
      if (PtSt != RKG_PG_PT_BUSY) {
        (VOID)RkgPgPtUnlock(Dev, Tok[1]);            // BUSY：源表那把锁在另一条路径手里，由它结束
      }
      return STATUS_SUCCESS;
    }
    // 写前清理 → dsb，同 UPDATE（RkgPgExecUpdate 打开之后那一段的理由与 Arm ARM 原文）：目的段防旧脏行在写后清理时盖掉
    // 新写的项；源段经写合并映射读，先清掉可能留着的脏行，读到的才是内存里的最新值。两段都用新映射的地址。
    RkgDcCleanRange(Dev, (PVOID)(SrcPt.Tab + SrcStart), (SIZE_T)Hdr->Num * sizeof(ULONG64));
    RkgDcCleanRange(Dev, (PVOID)(DstPt.Tab + Hdr->StartIndex), (SIZE_T)Hdr->Num * sizeof(ULONG64));
    GpuBarrier();
  } else {
    DstPt.Tab = (volatile ULONG64 *)Hdr->CpuVirtual;  // 立即路径：DDI 调用期间地址有效，不锁页
    DstPt.Lock = NULL;
    SrcPt.Tab = (volatile ULONG64 *)SrcVa;
    SrcPt.Lock = NULL;
  }
  Dst = DstPt.Tab + Hdr->StartIndex;
  Src = SrcPt.Tab + SrcStart;
  for (i = 0; i < (ULONG)Hdr->Num; i++) {
    Dst[i] = Src[i];                                 // 源已是 LPAE 描述符（本驱动写的，含改写过的预留项），原样拷
  }
  GpuBarrier();
  RkgDcCleanRange(Dev, (PVOID)Dst, (SIZE_T)Hdr->Num * sizeof(ULONG64));
  GpuBarrier();                                      // 维护完成要同一颗 CPU 的 DSB（理由同 RkgPgExecUpdate）
  RkgDiagAddPg(Dev, RKG_PGC_PTE_WRITTEN, (LONG)Hdr->Num);
  if (Queued) {
    RkgPgPtClose(Dev, &SrcPt);                      // 先解两张映射，再结束两把锁
    RkgPgPtClose(Dev, &DstPt);
    (VOID)RkgPgPtUnlock(Dev, Tok[0]);
    (VOID)RkgPgPtUnlock(Dev, Tok[1]);
  }
  // 影子页表：这条记录没有进程、没有 VA 也没有级（CpuVirtual 是目标表、FirstPteVirtualAddress 复用为源表、Level 恒 0），
  //   定位不到被改写的映射属于哪个进程、在影子里的哪个槽，只能把本设备全部进程的影子在 4 GiB 以下整张清空，之后由
  //   叶级写入补齐。
  RkgVidShadHook(Dev, NULL, RKG_POP_COPY_PAGE_TABLE_ENTRIES, 0ull, (UINT32)Hdr->Num, 0u, NULL, 0u,
                 (const VOID *)(ULONG_PTR)Hdr->FirstPteVirtualAddress, (const VOID *)Hdr->CpuVirtual);
  return STATUS_SUCCESS;
}

// 执行 FLUSH_TLB 记录：hProcess → VM，占 AS 时 LOCK(Start, End − Start) → UNLOCK（后者已含 RkgFlushCaches，不再调一次）；
// 不占 AS 时写 'D' 日志并返回成功（TLB 属于 AS）。占 AS 而失效没做成 → RKG_PG_ST_WAIT_RESET（这个分页包压到复位之后完成，
// 见 wddmif.h 的 RKG_PG_ST_*）。
static NTSTATUS
RkgPgExecFlush (_In_ PGPU_DEVICE Dev, _In_ const RKG_PAGING_REC *Hdr)
{
  PRKG_PROCESS P = RkgPgProcLive(Dev, Hdr->hProcess);   // 不解引用可能已释放的 hProcess（RkgPgProcLive）
  LONG         Nth;
  BOOLEAN      MustWait = FALSE;

  if (P == NULL) {
    if (Hdr->hProcess != NULL) {
      Nth = RkgDiagCountPg(Dev, RKG_PGC_PROC_GONE);
      GpuLog(Nth <= (LONG)RKG_PG_WARN_FIRST ? 'W' : 'D', "pg flush_tlb #%ld: process %p is gone or not ours (va %llx +%llx), skipped",
             Nth, Hdr->hProcess, Hdr->FirstPteVirtualAddress, Hdr->Num);
    }
    return STATUS_SUCCESS;
  }
  if (!RkgPgAsFlush(Dev, P, Hdr->FirstPteVirtualAddress, Hdr->Num, "flush_tlb", &MustWait)) {
    GpuLog('D', "pg flush_tlb: process %p va %llx +%llx root seg %u off %llx: not bound to an AS, nothing to do", P,
           Hdr->FirstPteVirtualAddress, Hdr->Num, Hdr->DriverProtection, Hdr->StartIndex);
  }
  return MustWait ? RKG_PG_ST_WAIT_RESET : STATUS_SUCCESS;
}

/* wddmif.h 的 RKG_PG_ST_*：记录的执行接口。ddi.c 的 SubmitCommandVirtual(Flags.Paging = 1) 与 submit.c 的 RkgHwqRunPagingTable
 * （系统上下文硬件队列）逐条调用（记录遍历规则见文件头）。按 Op 分派到与立即路径共用的执行函数。PASSIVE，调用方持 PagingLock。
 * 返返回非 SUCCESS 只表示"这条被拒并已记日志"；分页包不能失败（文档把失败当致命），调用方应继续执行后续记录并仍然上报完成。
 * 返返回 RKG_PG_ST_WAIT_RESET（成功码）表示页表已写、TLB 失效没做成：继续执行后续记录，但这个分页包压到复位之后再报完成。
 * 页表已被 VidMm 撤掉、或进程已销毁、或令牌已结束（重复执行的副本）而作废的记录返回成功（已计数并记日志），见第 2 节节首。
 * UPDATE 与 COPY 记录必须带记录尾（RKG_PG_RF_PT_PA，页表物理地址 + 锁令牌）：没有尾就既核不了保存的 CPU 地址、
 * 也结束不了页表锁，拒绝、一项不写。 */
_IRQL_requires_(PASSIVE_LEVEL)
NTSTATUS RkgPagingExecute(_In_ PGPU_DEVICE Dev, _In_ const RKG_PAGING_REC *Rec)
{
  ULONG64 Tail[4];

  if (Dev == NULL || Rec == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  RkgDiagCountPg(Dev, RKG_PGC_EXECUTED);
  switch (Rec->Op) {
  case RKG_POP_UPDATE_PAGE_TABLE: {
    ULONG64 PteBytes = (Rec->Flags & RKG_PRF_REPEAT) ? sizeof(DXGK_PTE) : Rec->Num * sizeof(DXGK_PTE);

    if (Rec->DataBytes < sizeof(DXGK_PTE) || (ULONG64)Rec->DataBytes < PteBytes) {
      RkgDiagCountPg(Dev, RKG_PGC_BAD);
      GpuLog('E', "pg exec: update record carries %u bytes of PTEs for %llu entries (skipped)", Rec->DataBytes, Rec->Num);
      return STATUS_INVALID_PARAMETER;
    }
    if (!RkgPgRecTail(Rec, PteBytes, 2u, Tail)) {
      RkgDiagCountPg(Dev, RKG_PGC_BAD);
      GpuLog('E', "pg exec: update record (pt %p, flags 0x%x, %u data bytes for %llu entries) carries no record tail (page-table "
             "physical address + lock token); the saved CPU address is not trusted after the DDI, nothing written",
             Rec->CpuVirtual, Rec->Flags, Rec->DataBytes, Rec->Num);
      return STATUS_INVALID_PARAMETER;
    }
    return RkgPgExecUpdate(Dev, Rec, Rec->Pte, TRUE, Tail[0], Tail[1]);
  }
  case RKG_POP_COPY_PAGE_TABLE_ENTRIES:
    if (!RkgPgRecTail(Rec, 0ull, 4u, Tail)) {
      RkgDiagCountPg(Dev, RKG_PGC_BAD);
      GpuLog('E', "pg exec: copy record (dst %p, flags 0x%x, %u data bytes) carries no record tail (page-table physical addresses "
             "+ lock tokens); the saved CPU addresses are not trusted after the DDI, nothing written", Rec->CpuVirtual, Rec->Flags,
             Rec->DataBytes);
      return STATUS_INVALID_PARAMETER;
    }
    return RkgPgExecCopy(Dev, Rec, TRUE, &Tail[0], &Tail[2]);
  case RKG_POP_FLUSH_TLB:
    return RkgPgExecFlush(Dev, Rec);
  case RKG_POP_NOP:
    return STATUS_SUCCESS;
  case RKG_POP_SIGNAL_MONITORED_FENCE: {
    // 内核提交的写栅栏（hwq.c 的 SignalMonitoredFence 追加并登记的记录）。载荷是 RKG_HWQ_FENCE_REC，只用来查登记表；
    // 写的地址与值取登记的那一份，查不到或不一致时不写并记原因（hwq.c 的 RkgHwqFenceRecExecute）。
    // 这一层不知道提交号与上下文：两项传 0，日志里的记录序号能与 SignalMonitoredFence 的 kernel fence #n 一行配对。
    NTSTATUS St = RkgHwqFenceRecExecute(Dev, "paging command table", NULL, 0ull, Rec->Pte, Rec->DataBytes);

    if (!NT_SUCCESS(St)) {
      RkgDiagCountPg(Dev, RKG_PGC_BAD);
    }
    return St;
  }
  default:
    RkgDiagCountPg(Dev, RKG_PGC_BAD);
    GpuLog('W', "pg exec: unexpected record op %u (treated as no-op)", Rec->Op);
    return STATUS_SUCCESS;
  }
}

// =====================================================================================================================
// 2.9 丢弃路径：结束不会再执行的记录的页表锁（wddmif.h 的声明）
//
// 结束一把锁的判据只有一个：同一令牌的这条记录以后还可能被执行吗（VidMm 照常提交这份缓冲，或系统以同一份私有数据
// 重提交）。可能执行的不能结束。各调用点的结论：
//   * paging.c 的 RkgPgBuildUpdate / RkgPgBuildCopy 写不下：只结束没写进缓冲的那一条（RkgPgPtUnlock），不调本函数——
//     已写进缓冲的记录随当前缓冲照常提交（见 RkgPgBuildUpdate 的注释与 WDK 原文）。
//   * submit.c 的 RkgJobFree（系统上下文队列的作业：复位窗口里系统已作废的提交、队列拆除、TDR 拆除，以及执行完之后的
//     正常释放）：调。SysPrivCopy 是这些令牌的唯一载体——DXGKARG_SUBMITCOMMANDTOHWQUEUE 的私有数据 "will be freed upon
//     the return from DxgkDdiSubmitCommandToHwQueue"
//     [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgkarg_submitcommandtohwqueue.md:73]，
//     Flags.Resubmission 的文档只写了 DXGKARG_SUBMITCOMMAND 与 DxgkDdiSubmitCommandVirtual
//     [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgk_submitcommandflags.md:103]；
//     整卡复位之前系统经 VidSchiSimulateProgressFenceCompletion 替已交的提交写进度栅栏、按完成收尾，不重交
//     （docs/kmd/hw-scheduling/suspend-reset/design.md:138，dxgmms2 反汇编与开发板实测）。硬件队列没有以同一份私有数据
//     重提交的语义；副本随作业释放，其中没执行的记录再也不会执行。执行过的查不到令牌，无操作。
//   * ddi.c 的 Resubmission 跳过：调。RkgRetirePagingResubmit 只认领"切点之后已同步执行过"的包，首次提交时已逐条执行、
//     令牌已结束（无操作）；万一认领的不是同一包，这一包此后也不再执行（它的栅栏随认领登记为已完成），结束是对的。
//   * ddi.c 与 submit.c 的 RkgHwqRunPagingTable 遍历中断（记录长度越过私有数据）：不调。剩下的记录定位不到——本函数
//     也会在同一条检查上停下，一把锁都结束不了；同一份字节被重提交时遍历停在同一处，它们也不会执行。这些令牌由设备
//     停止 / 卸载的 RkgPagingPtLocksDrain 收回（'E' 行带三个计数）。生成端（RkgPgEmit）不会写出这种布局。
//   * 设备停止 / 卸载（RkgPagingPtLocksDrain）：先由 RkgPgPtEndBuiltBuffers 按分页缓冲的批次结束"系统建了这份缓冲、
//     从没提交"的记录（每次停止都会剩下几百个，见该函数的注释与 3 节节首的批次说明），剩下的（取锁时没有缓冲归属）才
//     走 'E' 兜底。
// =====================================================================================================================

// 结束一段分页记录里还没执行的那些记录所占的页表锁。步进与执行端同一规则（RKG_PAGING_REC_BYTES），条数 =
// DmaBytes / RKG_PAGING_DMA_TOKEN_BYTES。幂等：执行过的记录查不到令牌，什么都不做。调用方须先确认这些记录以后不会
// 再被执行（节首的判据）。返回扫过的记录条数（记录长度不自洽时提前停：剩下的记录位置不明，它们的令牌结束不到，由设备
// 停止时的核对收尾）。≤ DISPATCH（submit.c 的作业释放路径里有调用；只碰自旋锁与非分页内存）。
_IRQL_requires_max_(DISPATCH_LEVEL) ULONG
RkgPagingDropRecords (_In_ PGPU_DEVICE Dev, _In_opt_ PVOID PrivData, _In_ ULONG PrivBytes, _In_ ULONG DmaBytes)
{
  PUCHAR  P = (PUCHAR)PrivData;
  ULONG   Left = (P != NULL) ? PrivBytes : 0;
  ULONG   N = DmaBytes / RKG_PAGING_DMA_TOKEN_BYTES;
  ULONG64 Tail[4];
  ULONG   Ended = 0;
  ULONG   i;

  if (Dev == NULL) {
    return 0;
  }
  for (i = 0; i < N; i++) {
    const RKG_PAGING_REC *Rec = (const RKG_PAGING_REC *)P;
    ULONG                 Bytes;

    if (Left < RKG_PAGING_REC_HDR_BYTES || Rec->DataBytes > Left - RKG_PAGING_REC_HDR_BYTES) {
      break;
    }
    Bytes = RKG_PAGING_REC_BYTES(Rec);
    if (Rec->Op == RKG_POP_UPDATE_PAGE_TABLE) {
      ULONG64 PteBytes = (Rec->Flags & RKG_PRF_REPEAT) ? sizeof(DXGK_PTE) : Rec->Num * sizeof(DXGK_PTE);

      if (RkgPgRecTail(Rec, PteBytes, 2u, Tail) && RkgPgPtUnlock(Dev, Tail[1])) {
        Ended++;
      }
    } else if (Rec->Op == RKG_POP_COPY_PAGE_TABLE_ENTRIES) {
      if (RkgPgRecTail(Rec, 0ull, 4u, Tail)) {
        Ended += RkgPgPtUnlock(Dev, Tail[2]) ? 1u : 0u;
        Ended += RkgPgPtUnlock(Dev, Tail[3]) ? 1u : 0u;
      }
    }
    P += Bytes;
    Left -= Bytes;
  }
  if (Ended != 0) {
    GpuLog('D', "pg drop: %u locked page table(s) ended without their record being executed (%u record(s) scanned)", Ended, i);
  }
  return i;
}

// 结束一份分页缓冲里的记录占的锁（设备停止 / 卸载时先走这一步，再做兜底核对）。判据与 2.9 节节首那条一样
// （"同一令牌的这条记录以后还可能被执行吗"），只是这里的"不会执行"由缓冲的边界给出：
//   * 一份分页缓冲被下一份替换掉之后（Dev->PgPtBatch 已经前进），它的记录只可能有两种下场 —— 随这份缓冲提交、已经
//     执行（令牌查不到，本函数什么都不做），或系统根本没提交这一份（记录永远不会执行，锁留在这里）。因此批次号小于
//     当前批次的一项一律结束：前者本来就是无操作，后者正是开发板上每次停止都剩下几百个的那一类；
//   * 批次号等于当前批次的是停止时还开着的那一份：系统仍可能提交它，结束它是不确定的（结束之后它若执行，记录按
//     "已结束"作废、一项不写）。这一份照旧结束 —— 现有做法（本次核对之后的兜底）也是全结束，不会更差 —— 但记 'W'
//     与前者分开，下一次上板能看出到底有没有这一份；
//   * 批次号 0 说明这把锁不是在生成分页缓冲时取的，不该存在：留在表里交给下面的 'E' 兜底，不当成正常结束。
// 逐项解锁、释放的顺序与 RkgPgPtUnlock 一致：先解打开期间的映射，再 MmUnlockPages、IoFreeMdl、放旁表项。≤ DISPATCH。
static LONG64
RkgPgPtEndBuiltBuffers (_In_ PGPU_DEVICE Dev, _In_z_ PCSTR Why)
{
  LIST_ENTRY Batch;
  PLIST_ENTRY E;
  KIRQL      Irql;
  LONG64     Now;
  LONG64     Closed = 0;
  LONG64     Open = 0;

  InitializeListHead(&Batch);
  Now = InterlockedCompareExchange64(&Dev->PgPtBatch, 0, 0);
  KeAcquireSpinLock(&Dev->PgPtLock, &Irql);
  // 先取下一项再摘链：摘下来挂进 Batch 之后 E->Flink 已经指向本地的链头
  for (E = Dev->PgPtList.Flink; E != &Dev->PgPtList; ) {
    PLIST_ENTRY    Next = E->Flink;
    RKG_PG_PTLOCK *L = CONTAINING_RECORD(E, RKG_PG_PTLOCK, Link);

    E = Next;
    if (L->Batch == 0) {
      continue;                                      // 取锁时没有正在生成的缓冲：留给兜底核对
    }
    if (L->Batch < (ULONG64)Now) {
      Closed++;
    } else {
      Open++;
    }
    RemoveEntryList(&L->Link);
    InitializeListHead(&L->Link);
    InsertTailList(&Batch, &L->Link);
    InterlockedIncrement64(&Dev->PgPtUnlocked);
    InterlockedDecrement64(&Dev->PgPtInFlight);
  }
  // 停止之后系统交来的第一份缓冲一定算新的一份（设备随后的 StartDevice 从零开始）
  InterlockedExchange64(&Dev->PgPtBufEnd, 0);
  KeReleaseSpinLock(&Dev->PgPtLock, Irql);
  while (!IsListEmpty(&Batch)) {
    RKG_PG_PTLOCK *L = CONTAINING_RECORD(RemoveHeadList(&Batch), RKG_PG_PTLOCK, Link);

    if (L->Map != NULL) {
      MmUnmapLockedPages(L->Map, L->Mdl);            // 打开之后没关上就停止：先解映射再解锁
    }
    MmUnlockPages(L->Mdl);
    IoFreeMdl(L->Mdl);
    ExFreePoolWithTag(L, RKG_POOL_TAG);
  }
  if (Closed != 0) {
    LONG64 Total = (LONG64)InterlockedAdd64(&Dev->PgPtEndedBuffer, Closed);

    GpuLog('I', "pg pt locks: %lld page table page(s) ended at %s without their record being executed: the OS built the paging "
           "buffers holding those records and never submitted them (buffer batch below %lld; locked %lld, unlocked %lld, %lld "
           "ended this way so far)", Closed, Why, Now, InterlockedCompareExchange64(&Dev->PgPtLocked, 0, 0),
           InterlockedCompareExchange64(&Dev->PgPtUnlocked, 0, 0), Total);
  }
  if (Open != 0) {
    (VOID)InterlockedAdd64(&Dev->PgPtEndedBuffer, Open);
    GpuLog('W', "pg pt locks: %lld page table page(s) of the paging buffer still open at %s (batch %lld) ended as well: its "
           "records may still be submitted by the OS and then be dropped as already finished", Open, Why, Now);
  }
  return Closed + Open;
}

// 设备停止/卸载：在途不为零说明某条记录没走到结束路径（丢了一条令牌）。先把系统建了、没提交的分页缓冲里的记录结束掉
// （RkgPgPtEndBuiltBuffers，正常路径上剩下的都在这里），再写一行 'E' 把三个计数与原因列出来，并把旁表里剩下的逐项解锁、
// 释放（设备随后的 StartDevice 从零开始）。'E' 只在剩下取锁时没有缓冲归属的项时出现 —— 那是真漏了一条结束路径。
// ≤ DISPATCH。
_IRQL_requires_max_(DISPATCH_LEVEL) VOID
RkgPagingPtLocksDrain (_In_ PGPU_DEVICE Dev, _In_z_ PCSTR Why)
{
  LIST_ENTRY Batch;
  KIRQL      Irql;
  LONG64     Flight;

  if (Dev == NULL) {
    return;
  }
  (VOID)RkgPgPtEndBuiltBuffers(Dev, Why);
  Flight = InterlockedCompareExchange64(&Dev->PgPtInFlight, 0, 0);
  if (Flight == 0) {
    return;
  }
  GpuLog('E', "pg pt locks: %lld page table page(s) still locked at %s (locked %lld, unlocked %lld, next token %lld) and none of "
         "them belongs to a paging buffer (batch 0): a record path missed its unlock; ending them one by one", Flight, Why,
         InterlockedCompareExchange64(&Dev->PgPtLocked, 0, 0), InterlockedCompareExchange64(&Dev->PgPtUnlocked, 0, 0),
         InterlockedCompareExchange64(&Dev->PgPtNextToken, 0, 0));
  InitializeListHead(&Batch);
  KeAcquireSpinLock(&Dev->PgPtLock, &Irql);
  while (!IsListEmpty(&Dev->PgPtList)) {
    InsertTailList(&Batch, RemoveHeadList(&Dev->PgPtList));
  }
  KeReleaseSpinLock(&Dev->PgPtLock, Irql);
  while (!IsListEmpty(&Batch)) {
    RKG_PG_PTLOCK *L = CONTAINING_RECORD(RemoveHeadList(&Batch), RKG_PG_PTLOCK, Link);

    if (L->Map != NULL) {
      MmUnmapLockedPages(L->Map, L->Mdl);            // 打开之后没关上就停止：先解映射再解锁
    }
    MmUnlockPages(L->Mdl);
    IoFreeMdl(L->Mdl);
    ExFreePoolWithTag(L, RKG_POOL_TAG);
    InterlockedIncrement64(&Dev->PgPtUnlocked);
    InterlockedDecrement64(&Dev->PgPtInFlight);
  }
}

// =====================================================================================================================
// 3. 记录生成（BuildPagingBuffer 的记录路径）
// =====================================================================================================================

// 把一条记录（头 + 附加数据）写进 pDmaBufferPrivateData，并在 DMA 缓冲写 8 字节令牌；两者都前移、余量相应减少。
// 放不下 → STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER（调用者记 MultipassOffset 进度后原样返回）。失败时缓冲与 A 一字节不动：
// 调用者据此只结束这一条的页表锁，此前已写出的记录照常随缓冲提交。
// 整条字节数用消费端（ddi.c 遍历）同一个宏 RKG_PAGING_REC_BYTES 算：先在本地头副本里填好 DataBytes 再求值，写出去的
// Tok.RecBytes、私有数据步进与 ddi.c 读回时的步进是同一公式；令牌字节数用 RKG_PAGING_DMA_TOKEN_BYTES。Dev 用于计数。
// Tail（TailBytes 为 8 的倍数）接在 Data 之后、一并计入 DataBytes：UPDATE / COPY 的记录尾（页表物理地址 + 锁令牌，
// 第 2 节节首），调用方同时在 Hdr->Flags 里置 RKG_PG_RF_PT_PA。
static NTSTATUS
RkgPgEmit (_In_ PGPU_DEVICE Dev, _Inout_ DXGKARG_BUILDPAGINGBUFFER *A, _In_ const RKG_PAGING_REC *Hdr,
           _In_reads_bytes_opt_(DataBytes) const VOID *Data, _In_ ULONG DataBytes,
           _In_reads_bytes_opt_(TailBytes) const VOID *Tail, _In_ ULONG TailBytes)
{
  RKG_PAGING_REC   Head;                             // 记录头的本地副本（Pte[] 之前的部分；Pte[0] 不用）
  ULONG            RecBytes;
  RKG_PAGING_REC  *Rec;
  RKG_PG_DMA_TOKEN Tok;

  if ((DataBytes != 0 && Data == NULL) || (TailBytes != 0 && Tail == NULL)) {
    return STATUS_INVALID_PARAMETER;                 // 调用方写错：给了长度没给数据
  }
  RtlCopyMemory(&Head, Hdr, RKG_PAGING_REC_HDR_BYTES);
  Head.DataBytes = DataBytes + TailBytes;
  RecBytes = RKG_PAGING_REC_BYTES(&Head);
  if (A->pDmaBufferPrivateData == NULL || A->DmaBufferPrivateDataSize < RecBytes || A->DmaSize < RKG_PAGING_DMA_TOKEN_BYTES) {
    return STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER;
  }
  Rec = (RKG_PAGING_REC *)A->pDmaBufferPrivateData;
  RtlCopyMemory(Rec, &Head, RKG_PAGING_REC_HDR_BYTES);
  if (TailBytes != 0) {
    RtlCopyMemory((PUCHAR)Rec->Pte + DataBytes, Tail, TailBytes);
  }
  if (DataBytes != 0) {
    RtlCopyMemory(Rec->Pte, Data, DataBytes);
  }
  Tok.Op = Hdr->Op;
  Tok.RecBytes = RecBytes;
  RtlCopyMemory(A->pDmaBuffer, &Tok, sizeof(Tok));
  A->pDmaBufferPrivateData = (PUCHAR)A->pDmaBufferPrivateData + RecBytes;
  A->DmaBufferPrivateDataSize -= RecBytes;
  A->pDmaBuffer = (PUCHAR)A->pDmaBuffer + RKG_PAGING_DMA_TOKEN_BYTES;
  A->DmaSize -= RKG_PAGING_DMA_TOKEN_BYTES;
  RkgDiagCountPg(Dev, RKG_PGC_RECORDS);
  return STATUS_SUCCESS;
}

// UPDATE_PAGE_TABLE 的日志与生成时识别（立即路径与记录路径都在生成时调用一次，按操作数记）。
//   * 前 RKG_PG_LOG_FIRST 次用 'I'：参数全量 + 目标页表 MmGetPhysicalAddress + 前 3 项的原值 raw 与换算出的 pa
//     （pa = raw << 12）；之后 'D'。另打 hAllocation 是否本驱动分配及其私有标志、该进程 VM 的 AS（生成时只作日志）。
//   * Use64KBPages 'W'（按操作数只记一次）。
//   * hAllocation 的形态：NULL / 本驱动 / 别的 → halloc_null / halloc_ours / halloc_foreign（只计 Level 0）。
//   * 独占分配：本驱动分配带 F_EXCLUSIVE，而 hProcess 的 VM 代号 ≠ ExclusiveVmSeq → 'E' + excl_mismatch，PTE 按原样写。
//   * 驱逐通知：NotifyEviction → evict_notify；Level ≥ 1 且覆盖区与本进程预留区重叠（= 涉及装预留项的上级表或其上级）→
//     清链接位、resv_unlink、'W'（Level/FirstPteVirtualAddress/StartIndex/N），并调 RkgPgEvictHook。
//   * 预留项识别：Level == 1 + 覆盖区与预留区重叠 → 'I' + reserved_hits（改写在执行时，见 RkgPgExecUpdate）。
//   * 叶级越界：Level == 0 且覆盖区与本进程预留区重叠 → 'E' + resv_leaf_write（VidMm 不该写自管叶表拥有的范围）；
//     按原样写（写的是 VidMm 自己的表）。
static VOID
RkgPgLogUpdate (_In_ PGPU_DEVICE Dev, _In_ const DXGK_BUILDPAGINGBUFFER_UPDATEPAGETABLE *U, _In_ BOOLEAN Immediate,
                _In_opt_ PRKG_PROCESS P, _In_ BOOLEAN Ours, _In_ const RKG_ALLOC_INFO *Ai)
{
  LONG             Seq = InterlockedIncrement(&RkgPgUpdateSeq);
  CHAR             Lv = (Seq <= (LONG)RKG_PG_LOG_FIRST) ? 'I' : 'D';
  PHYSICAL_ADDRESS PtPa;
  ULONG64          Cov;
  ULONG64          Lo;
  ULONG64          Hi;
  ULONG            SlotFirst = 0;
  ULONG            SlotLast = 0;
  BOOLEAN          InResv = FALSE;
  ULONG            i;
  ULONG            Show;

  PtPa.QuadPart = 0;
  if (U->UpdateMode == DXGK_PAGETABLEUPDATE_CPU_VIRTUAL && RkgPgKernelVa(U->PageTableAddress.CpuVirtual)) {
    PtPa = MmGetPhysicalAddress(U->PageTableAddress.CpuVirtual);
  }
  GpuLog(Lv, "pg upd#%ld %s: proc %p lvl %u pt %p (pa %llx) idx %u n %u rep %u init %u evict %u 64k %u prot %llx va %llx mode %u "
         "alloc %p (%s flags %x excl %llx) as %ld", Seq, Immediate ? "immediate" : "queued", U->hProcess, U->PageTableLevel,
         U->PageTableAddress.CpuVirtual, (ULONG64)PtPa.QuadPart, U->StartIndex, U->NumPageTableEntries, (ULONG)U->Flags.Repeat,
         (ULONG)U->Flags.InitialUpdate, (ULONG)U->Flags.NotifyEviction, (ULONG)U->Flags.Use64KBPages, U->DriverProtection,
         U->FirstPteVirtualAddress, (ULONG)U->UpdateMode, U->hAllocation, Ours ? "ours" : (U->hAllocation != NULL ? "foreign" : "none"),
         (ULONG)Ai->PrivFlags, Ai->ExclusiveVmSeq, (P != NULL && P->Vm != NULL) ? P->Vm->AsId : -1L);
  if (U->pPageTableEntries != NULL && U->NumPageTableEntries != 0) {
    Show = U->Flags.Repeat ? 1u : min(U->NumPageTableEntries, 3u);
    for (i = 0; i < Show; i++) {
      const DXGK_PTE *E = &U->pPageTableEntries[i];
      ULONG64         Pa = 0;
      BOOLEAN         PaOk = RkgPgPtePa(Dev, E, &Pa, NULL);

      GpuLog(Lv, "  pte[%u] flags %llx valid %u seg %u raw %llx pa %llx%s", U->StartIndex + i,
             (ULONG64)E->Flags, (ULONG)E->Valid, (ULONG)E->Segment, (ULONG64)E->PageAddress, Pa,
             PaOk ? "" : " (bad segment)");
    }
  }
  if (U->Flags.Use64KBPages) {
    GpuLog('W', "pg upd#%ld: Use64KBPages set (GPUMMUCAPS reports no 64 KiB pages); using the 4 KiB entries", Seq);
  }
  // 根级（Level 3 = PageTableLevelCount − 1）更新的目标页表就是该进程的根表。生成时只记日志：RootPaSeen 与 Vm->RootPa 在
  // 执行时（RkgPgExecUpdate）才记——生成早于执行，那时表还没写。
  if (P != NULL && U->PageTableLevel == RKG_PG_LEVELS - 1 && PtPa.QuadPart != 0 && P->RootPaSeen != (ULONG64)PtPa.QuadPart) {
    GpuLog('I', "pg upd#%ld: process %p root table observed at pa %llx (was %llx; vm root %llx from %s; recorded at execution)", Seq,
           P, (ULONG64)PtPa.QuadPart, P->RootPaSeen, (P->Vm != NULL) ? P->Vm->RootPa : 0ull,
           (P->Vm != NULL && P->Vm->RootFromDdi) ? "SetRootPageTable" : "lvl-3 UPDATE");
  }
  // hAllocation 的形态只计 Level 0，与 RkgPgBuildUpdate 里并入 F_UNCACHED 的层级条件一致。上级表更新的 hAllocation 是 NULL
  // 还是 VidMm 的页表分配未确认，计进来会稀释命中率；Level ≥ 1 不另计（upd# 日志照打）。
  if (U->PageTableLevel == 0) {
    RkgDiagCountPg(Dev, (U->hAllocation == NULL) ? RKG_PGC_HALLOC_NULL : (Ours ? RKG_PGC_HALLOC_OURS : RKG_PGC_HALLOC_FOREIGN));
  }
  // 独占分配被映进别的进程——只记 'E' + 计数、按原样写（分页包不能失败；写无效项会让合法使用者出现难查的页错误）
  if (Ours && (Ai->PrivFlags & RKG_ALLOC_PRIV_F_EXCLUSIVE) != 0 && P != NULL && P->Vm != NULL && Ai->ExclusiveVmSeq != P->Vm->Seq) {
    RkgDiagCountPg(Dev, RKG_PGC_EXCL_MISMATCH);
    GpuLog('E', "pg upd#%ld: exclusive allocation %p (vm seq %llu) mapped into process %p (vm seq %llu) at va %llx; "
           "written anyway", Seq, U->hAllocation, Ai->ExclusiveVmSeq, P, P->Vm->Seq, U->FirstPteVirtualAddress);
  }
  if (P != NULL && U->PageTableLevel < RKG_PG_LEVELS && U->NumPageTableEntries != 0) {
    Cov = RkgPgCoverage(U->PageTableLevel);
    Lo = U->FirstPteVirtualAddress;
    Hi = Lo + (ULONG64)U->NumPageTableEntries * Cov;
    InResv = RkgPgResvSlots(P, Lo, Hi, &SlotFirst, &SlotLast);
    if (U->Flags.NotifyEviction && U->PageTableLevel >= 1 && InResv) {
      // 装预留项的上级表（或其上级）即将被驱逐 → 该进程的 GPU 映射（含内核对象的环）将失效
      RkgPgLinkSet(P, SlotFirst, SlotLast, FALSE);
      RkgDiagCountPg(Dev, RKG_PGC_RESV_UNLINK);
      GpuLog('W', "pg resv evict: process %p (pid %p) page table about to be evicted: level %u va %llx start %u n %u pt %p covers "
             "reservation [%llx, %llx) slots %u..%u -> unlinked (linked now %u/%u)", P, P->Pid, U->PageTableLevel, Lo, U->StartIndex,
             U->NumPageTableEntries, U->PageTableAddress.CpuVirtual, P->ResvStart, P->ResvStart + P->ResvSize, SlotFirst, SlotLast,
             RkgPgLinkedCount(P), RKG_RESV_LEAVES);
      RkgPgEvictHook(P, FALSE);                      // 只记：随后 Level 2 记录的接回立即恢复链接位；组只在真脱链（Level 3）时挂起离槽
    }
    if (U->PageTableLevel == 1 && InResv) {
      RkgDiagCountPg(Dev, RKG_PGC_RESERVED_HITS);
      GpuLog('I', "pg resv: proc %p (pid %p) level-1 update [%llx, %llx) overlaps reservation [%llx, %llx): first entry valid %u "
             "raw %llx -> %s", U->hProcess, P->Pid, Lo, Hi, P->ResvStart, P->ResvStart + P->ResvSize,
             (ULONG)(U->pPageTableEntries ? U->pPageTableEntries[0].Valid : 0),
             (ULONG64)(U->pPageTableEntries ? U->pPageTableEntries[0].PageAddress : 0),
             (P->LeafCount == RKG_RESV_LEAVES) ? "reserved entries rewritten to KMD leaf tables at execution"
                                               : "left as given (no KMD leaf tables)");
    }
    if (U->PageTableLevel == 0 && InResv) {
      RkgDiagCountPg(Dev, RKG_PGC_RESV_LEAF_WRITE);
      GpuLog('E', "pg upd#%ld: leaf-level update [%llx, %llx) of process %p falls into its KMD leaf-table reservation "
             "[%llx, %llx) owned by KMD leaf tables (pt %p idx %u n %u) -- VidMm should not write there", Seq, Lo, Hi, P, P->ResvStart,
             P->ResvStart + P->ResvSize, U->PageTableAddress.CpuVirtual, U->StartIndex, U->NumPageTableEntries);
    }
  }
  if (U->Flags.NotifyEviction) {
    RkgDiagCountPg(Dev, RKG_PGC_EVICT_NOTIFY);       // 全部驱逐通知（不论是否涉及预留区）
    if (!InResv || U->PageTableLevel == 0) {
      GpuLog(Lv, "pg upd#%ld: NotifyEviction level %u va %llx start %u n %u pt %p (does not cover the KMD leaf-table reservation)", Seq,
             U->PageTableLevel, U->FirstPteVirtualAddress, U->StartIndex, U->NumPageTableEntries, U->PageTableAddress.CpuVirtual);
    }
  }
}

// 生成 UPDATE_PAGE_TABLE 的记录或当场执行
static NTSTATUS
RkgPgBuildUpdate (_In_ PGPU_DEVICE Dev, _Inout_ DXGKARG_BUILDPAGINGBUFFER *A)
{
  const DXGK_BUILDPAGINGBUFFER_UPDATEPAGETABLE *U = &A->UpdatePageTable;
  PRKG_PROCESS   P = RkgPgProc(U->hProcess);
  RKG_ALLOC_INFO Ai;
  RKG_PAGING_REC Hdr;
  ULONG64        Tail[2];                            // 记录尾：目标表物理地址、锁令牌
  ULONG64        PtPaSeen;                           // 锁之前观测到的目标表物理地址（锁不住时核对"还是同一张表"）
  LONG           Nth;
  BOOLEAN        OkNow;
  ULONG          Done;
  ULONG          Room;
  ULONG          K;
  NTSTATUS       St;
  BOOLEAN        Ours;
  BOOLEAN        Valid;
  BOOLEAN        Pending;

  // 分配查询在生成时做（BuildPagingBuffer 时该分配一定活着；执行时不再访问 hAllocation）
  Ours = RkgAllocQuery(Dev, U->hAllocation, &Ai);

  // RkgPgLogUpdate（upd# 详细日志 + 生成时识别与计数）按操作数记，每个 UPDATE_PAGE_TABLE 只记一次：
  //   * 一次调用就做完的三条路径（参数非法按空操作、立即执行、无私有数据区当场执行）不会 multipass 重调：入口记；
  //   * 记录路径：首块就放不下时返返回 INSUFFICIENT 而 MultipassOffset 仍是 0，dxgkrnl 换缓冲重调时还会以 0 进来——所以推迟到
  //     "Done == 0 且本次至少写出一条记录"之后才记（下面循环里）；NumPageTableEntries == 0 没有记录可写、本次就做完，循环后记。
  //   upd# 序号规则：全局 RkgPgUpdateSeq，每记一次 +1，前 RKG_PG_LOG_FIRST 次 'I'，不再被重调重复占用。
  Valid = (BOOLEAN)(U->UpdateMode == DXGK_PAGETABLEUPDATE_CPU_VIRTUAL && U->PageTableLevel < RKG_PG_LEVELS &&
                    (U->NumPageTableEntries == 0 || U->pPageTableEntries != NULL));
  Pending = (BOOLEAN)(A->MultipassOffset == 0);        // 本操作还没记过（续写剩余项的重调 MultipassOffset > 0）
  if (Pending && !(Valid && A->pDmaBuffer != NULL && A->pDmaBufferPrivateData != NULL)) {
    RkgPgLogUpdate(Dev, U, (BOOLEAN)(A->pDmaBuffer == NULL), P, Ours, &Ai);
    Pending = FALSE;
  }
  if (!Valid) {
    // GPUMMUCAPS 报 CPU_VIRTUAL；其它模式或非法层级不该来——记日志按空操作（返回成功，不返回失败码）
    RkgDiagCountPg(Dev, RKG_PGC_BAD);
    GpuLog('E', "pg update ignored: mode %u level %u entries %p n %u", (ULONG)U->UpdateMode, U->PageTableLevel,
           U->pPageTableEntries, U->NumPageTableEntries);
    return STATUS_SUCCESS;
  }

  RtlZeroMemory(&Hdr, sizeof(Hdr));
  Hdr.Op = RKG_POP_UPDATE_PAGE_TABLE;
  Hdr.Flags = (U->Flags.Repeat ? RKG_PRF_REPEAT : 0) | (U->Flags.InitialUpdate ? RKG_PRF_INITIAL_UPDATE : 0) |
              (U->Flags.NotifyEviction ? RKG_PG_RF_NOTIFY_EVICTION : 0) |
              ((P != NULL && P->Vm != NULL && P->Vm->AsId > 0) ? RKG_PRF_NEED_AS_FLUSH : 0);   // 生成时的位只作日志
  Hdr.hProcess = U->hProcess;
  Hdr.CpuVirtual = U->PageTableAddress.CpuVirtual;
  // 记录里的 DriverProtection 是 32 位（wddmif.h）：执行时只看 RKG_PROT_* 的低 3 位，系统给的高 32 位不用
  Hdr.DriverProtection = (UINT32)U->DriverProtection;
  // 分配序号在生成时取（执行时不再访问 hAllocation），执行时记进该进程 VM 的映射变更表；只叶级有意义
  Hdr.AllocSeq = (U->PageTableLevel == 0 && Ours) ? (UINT32)Ai.Seq : 0u;
  if (U->PageTableLevel == 0 && Ours && (Ai.PrivFlags & RKG_ALLOC_PRIV_F_UNCACHED) != 0) {
    Hdr.DriverProtection |= (UINT32)RKG_PROT_UNCACHED;   // 分配级 F_UNCACHED 并进记录
  } else if (U->PageTableLevel == 0 && U->hAllocation == NULL && U->NumPageTableEntries != 0 && U->pPageTableEntries[0].Valid) {
    ULONG64 Pa0 = 0;
    BOOLEAN Pa0Ok = RkgPgPtePa(Dev, &U->pPageTableEntries[0], &Pa0, NULL);

    // dxgkrnl 自有的页（monitored fence 存储等，没有 hAllocation）一律 GPU 非缓存：fence 的 GPU VA 要按 I/O 一致映射，
    // 本平台不一致（qai.c 的 CacheCoherent = 0），进 L2 就会留下旧值。
    Hdr.DriverProtection |= (UINT32)RKG_PROT_UNCACHED;
    if (P != NULL && InterlockedExchange(&P->OsLeafNcSeen, 1) == 0) {
      GpuLog('D', "pg: process %p: dxgkrnl-owned leaf va %llx n %u (first pa %llx%s) mapped GPU-uncached (first hit only)", P,
             U->FirstPteVirtualAddress, U->NumPageTableEntries, Pa0, Pa0Ok ? "" : " (bad segment)");
    }
  }
  Hdr.Level = U->PageTableLevel;

  // 立即执行判据 = pDmaBuffer == NULL（分页进程页表初始化等）；InitialUpdate 只记日志
  if (A->pDmaBuffer == NULL) {
    Hdr.StartIndex = U->StartIndex;
    Hdr.Num = U->NumPageTableEntries;
    Hdr.FirstPteVirtualAddress = U->FirstPteVirtualAddress;
    RkgDiagCountPg(Dev, RKG_PGC_IMMEDIATE);
    (VOID)RkgPgExecUpdate(Dev, &Hdr, U->pPageTableEntries, FALSE, 0ull, 0ull);
    return STATUS_SUCCESS;
  }
  if (A->pDmaBufferPrivateData == NULL) {
    // 私有数据区没给（PagingBufferPrivateDataSize = 0 的配置错）：无处放记录，永远 INSUFFICIENT 会卡死分页——当场执行并报错
    RkgDiagCountPg(Dev, RKG_PGC_BAD);
    GpuLog('E', "pg update: paging buffer has no private data (check PagingBufferPrivateDataSize); executed immediately");
    Hdr.StartIndex = U->StartIndex;
    Hdr.Num = U->NumPageTableEntries;
    Hdr.FirstPteVirtualAddress = U->FirstPteVirtualAddress;
    (VOID)RkgPgExecUpdate(Dev, &Hdr, U->pPageTableEntries, FALSE, 0ull, 0ull);
    return STATUS_SUCCESS;
  }

  // 记录路径：一张表最多 512 项 × 16 B，可能一条放不下——按余量切块，MultipassOffset = 已写项数（驱动自用进度）。
  // 每条记录写之前先把目标页表页锁住（DDI 内，地址有效）、令牌与物理地址一起进记录尾（第 2 节节首），余量先扣掉尾。
  Hdr.Flags |= RKG_PG_RF_PT_PA;
  PtPaSeen = RkgPgVaPa(U->PageTableAddress.CpuVirtual);   // 一次观测：锁不住时用它核对保存的地址没被换页
  for (Done = A->MultipassOffset; Done < U->NumPageTableEntries; Done += K) {
    Room = (A->DmaBufferPrivateDataSize > RKG_PAGING_REC_HDR_BYTES + RKG_PG_TAIL_UPDATE_BYTES) ?   // 记录头与尾之外能放几项
           (A->DmaBufferPrivateDataSize - RKG_PAGING_REC_HDR_BYTES - RKG_PG_TAIL_UPDATE_BYTES) / sizeof(DXGK_PTE) : 0;
    K = U->Flags.Repeat ? (Room >= 1 ? U->NumPageTableEntries - Done : 0) : min(U->NumPageTableEntries - Done, Room);
    Hdr.StartIndex = (ULONG64)U->StartIndex + Done;
    Hdr.Num = K;
    Hdr.FirstPteVirtualAddress = U->FirstPteVirtualAddress + (ULONG64)Done * RkgPgCoverage(U->PageTableLevel);
    if (K == 0) {
      St = STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER;
    } else if (!RkgPgPtLock(Dev, U->PageTableAddress.CpuVirtual, &Tail[0], &Tail[1])) {
      // 页表页锁不住（MDL 或旁表项拿不到、MmProbeAndLockPages 抛异常）：这段不能排成记录 —— 排队的记录只能经锁住的
      // 页写。退回立即路径：此刻还在 BuildPagingBuffer 里、CpuVirtual 有效，先核对它仍映射着本次操作开始时看到的
      // 那一页（RkgPgPaStill），再按立即路径（Queued = FALSE、令牌 0）当场写这一段。取舍：
      //   * 不返回失败码：DxgkDdiBuildPagingBuffer 只列 STATUS_SUCCESS / STATUS_GRAPHICS_ALLOCATION_BUSY /
      //     STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER 三个返回码
      //     [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_buildpagingbuffer.md:62-68]，
      //     没列出的失败码等于让这次分页操作失败，而分页失败在 VidMm 里是致命的（0x113/0x119 一类），比一条记录
      //     走退化路径更糟；
      //   * 也不用 INSUFFICIENT_DMA_BUFFER 逼系统换缓冲重调：重调时还是锁不住，只会空转；
      //   * 当场写比排队次序早：同一包里"后一条写依赖前一条结果"的次序只在锁不住这个退化场景下可能与记录次序不同
      //     （已排队的记录之间的相对次序不受影响）。
      Nth = InterlockedIncrement(&RkgPgPtFallback);
      RkgDiagCountPg(Dev, RKG_PGC_BAD);
      RkgDiagCountPg(Dev, RKG_PGC_IMMEDIATE);
      OkNow = RkgPgPaStill(U->PageTableAddress.CpuVirtual, PtPaSeen);
      GpuLog(Nth <= (LONG)RKG_PG_WARN_FIRST ? 'E' : 'D', OkNow
             ? "pg update: page table %p cannot be locked for the queued record: entries %llu..%llu (level %u) written in place "
               "inside the DDI instead (fallback #%ld)"
             : "pg update: page table %p cannot be locked for the queued record and no longer maps the page it did when the "
               "operation started: entries %llu..%llu (level %u) not written (fallback #%ld)",
             U->PageTableAddress.CpuVirtual, Hdr.StartIndex, Hdr.StartIndex + K - 1, U->PageTableLevel, Nth);
      if (OkNow) {
        (VOID)RkgPgExecUpdate(Dev, &Hdr, U->Flags.Repeat ? &U->pPageTableEntries[0] : &U->pPageTableEntries[Done],
                              FALSE, 0ull, 0ull);
      }
      St = STATUS_SUCCESS;                           // 这一段已处理完（写了或核对不过），循环按 Done += K 前进
    } else {
      St = RkgPgEmit(Dev, A, &Hdr, U->Flags.Repeat ? &U->pPageTableEntries[0] : &U->pPageTableEntries[Done],
                     (U->Flags.Repeat ? 1u : K) * (ULONG)sizeof(DXGK_PTE), Tail, RKG_PG_TAIL_UPDATE_BYTES);
      if (St != STATUS_SUCCESS) {
        (VOID)RkgPgPtUnlock(Dev, Tail[1]);           // 这条没写进缓冲（RkgPgEmit 失败时一字节不写）：只有它的锁在这里结束
      }
    }
    if (St != STATUS_SUCCESS) {
      // 本次调用此前已写进缓冲的记录（同一操作的前几块，以及同一缓冲里更早的操作）不结束：它们随当前缓冲照常提交执行。
      //   WDK 示例原文："If STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER, submit the current paging buffer to the scheduler to
      //   let the GPU start working on a partial transfer."；同一文档："for a given requested paging operation that fills
      //   multiple paging buffers, the scheduler calls the driver's DxgkDdiSubmitCommand function multiple times for each
      //   partial paging buffer to submit each buffer independently."
      //   [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_buildpagingbuffer.md:83,225-230]
      //   MultipassOffset = 已写项数、下一次调用从这里续写，本身也是"已写的不丢"的意思。已写记录的锁由它们执行时结束；
      //   万一 VidMm 不提交这份缓冲（别的失败码之后），由设备停止时的 RkgPagingPtLocksDrain 收回。在这里结束已写记录
      //   的锁，开发板上第一块执行时报 "already finished" 被作废（开发板实测）。
      if (St == STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER) {
        A->MultipassOffset = Done;
        RkgDiagCountPg(Dev, RKG_PGC_INSUFFICIENT);
      }
      return St;
    }
    if (Pending) {                                   // Done == 0 的首块已写出——此后的重调 MultipassOffset > 0，不会再记
      Pending = FALSE;
      RkgPgLogUpdate(Dev, U, FALSE, P, Ours, &Ai);
    }
  }
  if (Pending) {
    RkgPgLogUpdate(Dev, U, FALSE, P, Ours, &Ai);     // NumPageTableEntries == 0（没有记录可写，本次就做完）
  }
  A->MultipassOffset = 0;
  return STATUS_SUCCESS;
}

// 生成 COPY_PAGE_TABLE_ENTRIES 的记录：每个 range 一条记录（附加数据只有记录尾：目的表、源表的物理地址与锁令牌，DDI 内
// 取；执行时才读源——同一分页包里前面的 UPDATE 可能刚改过源表）；立即路径逐 range 当场拷、不锁页。
// MultipassOffset = 已写 range 数。
// 'I' copy_pte 日志按操作数只记一次——立即路径与无 range 时入口记；记录路径在 MultipassOffset == 0 且本次写出第一条记录后记
// （首块放不下、以 0 重调时不重复）。
static NTSTATUS
RkgPgBuildCopy (_In_ PGPU_DEVICE Dev, _Inout_ DXGKARG_BUILDPAGINGBUFFER *A)
{
  const DXGK_BUILDPAGINGBUFFER_COPYPAGETABLEENTRIES *C = &A->CopyPageTableEntries;
  RKG_PAGING_REC Hdr;
  ULONG64        Tail[4] = { 0ull, 0ull, 0ull, 0ull };   // 记录尾：目的表 PA、源表 PA、目的令牌、源令牌（立即路径不用）
  ULONG64        DstPaSeen;                          // 锁之前观测到的目的表 / 源表物理地址（锁不住时核对）
  ULONG64        SrcPaSeen;
  LONG           Nth;
  BOOLEAN        OkNow;
  ULONG          R;
  NTSTATUS       St;
  BOOLEAN        Immediate = (BOOLEAN)(A->pDmaBuffer == NULL || A->pDmaBufferPrivateData == NULL);
  BOOLEAN        Pending = (BOOLEAN)(A->MultipassOffset == 0);

  if (Pending && (Immediate || C->NumRanges == 0 || C->pRanges == NULL)) {
    GpuLog('I', "pg copy_pte: %u ranges%s", C->NumRanges, A->pDmaBuffer == NULL ? " (immediate)" : "");
    Pending = FALSE;
  }
  if (C->NumRanges != 0 && C->pRanges == NULL) {
    RkgDiagCountPg(Dev, RKG_PGC_BAD);
    GpuLog('E', "pg copy_pte ignored: pRanges NULL");
    return STATUS_SUCCESS;
  }
  for (R = A->MultipassOffset; R < C->NumRanges; R++) {
    const DXGK_BUILDPAGINGBUFFER_COPY_RANGE *G = &C->pRanges[R];

    RtlZeroMemory(&Hdr, sizeof(Hdr));
    Hdr.Op = RKG_POP_COPY_PAGE_TABLE_ENTRIES;
    Hdr.CpuVirtual = (PVOID)(ULONG_PTR)G->DstPageTableAddress;
    Hdr.StartIndex = G->DstStartPteIndex;
    Hdr.Num = G->NumPageTableEntries;
    Hdr.FirstPteVirtualAddress = G->SrcPageTableAddress;
    Hdr.DriverProtection = G->SrcStartPteIndex;
    GpuLog('D', "  range %u: src %llx[%u] -> dst %llx[%u] n %u", R, G->SrcPageTableAddress, G->SrcStartPteIndex,
           G->DstPageTableAddress, G->DstStartPteIndex, G->NumPageTableEntries);
    if (Immediate) {
      if (A->pDmaBuffer != NULL) {
        RkgDiagCountPg(Dev, RKG_PGC_BAD);            // 同 UPDATE：无私有数据区的配置错，当场执行
      }
      RkgDiagCountPg(Dev, RKG_PGC_IMMEDIATE);
      (VOID)RkgPgExecCopy(Dev, &Hdr, FALSE, Tail, &Tail[2]);   // 立即路径两张表都不锁（令牌为 0）
      continue;
    }
    Tail[0] = 0ull;
    Tail[1] = 0ull;
    Tail[2] = 0ull;
    Tail[3] = 0ull;
    Hdr.Flags = RKG_PG_RF_PT_PA;
    DstPaSeen = RkgPgVaPa(Hdr.CpuVirtual);             // 锁之前各观测一次：锁不住时核对两张表都没被换页
    SrcPaSeen = RkgPgVaPa((const VOID *)(ULONG_PTR)G->SrcPageTableAddress);
    if (RkgPgPtLock(Dev, Hdr.CpuVirtual, &Tail[0], &Tail[2]) &&
        RkgPgPtLock(Dev, (const VOID *)(ULONG_PTR)G->SrcPageTableAddress, &Tail[1], &Tail[3])) {
      St = RkgPgEmit(Dev, A, &Hdr, NULL, 0, Tail, RKG_PG_TAIL_COPY_BYTES);
    } else {
      // 任一张页表页锁不住：已锁的那把先结束。两张表都还映射到开始时看到的那一页 → 这一拷在 DDI 内当场做；
      // 任一张核对不过 → 整个 range 作废、一项不写（只拷一半会留下源与目的不一致的页表）。理由与取舍同 UPDATE。
      (VOID)RkgPgPtUnlock(Dev, Tail[2]);
      (VOID)RkgPgPtUnlock(Dev, Tail[3]);
      Tail[0] = 0ull;
      Tail[1] = 0ull;
      Tail[2] = 0ull;
      Tail[3] = 0ull;
      Nth = InterlockedIncrement(&RkgPgPtFallback);
      RkgDiagCountPg(Dev, RKG_PGC_BAD);
      OkNow = (BOOLEAN)(RkgPgPaStill(Hdr.CpuVirtual, DstPaSeen) &&
                        RkgPgPaStill((const VOID *)(ULONG_PTR)G->SrcPageTableAddress, SrcPaSeen));
      if (OkNow) {
        RkgDiagCountPg(Dev, RKG_PGC_IMMEDIATE);
      }
      GpuLog(Nth <= (LONG)RKG_PG_WARN_FIRST ? 'E' : 'D', OkNow
             ? "pg copy: page tables %p -> %p cannot be locked for the queued record: range %u copies %u entr%s in place inside "
               "the DDI instead (fallback #%ld)"
             : "pg copy: page tables %p -> %p cannot be locked for the queued record and no longer map the pages they did when "
               "the operation started: range %u (%u entries) not copied (fallback #%ld)",
             (const VOID *)(ULONG_PTR)G->SrcPageTableAddress, Hdr.CpuVirtual, R, G->NumPageTableEntries,
             (G->NumPageTableEntries == 1u) ? "y" : "ies", Nth);
      if (OkNow) {
        (VOID)RkgPgExecCopy(Dev, &Hdr, FALSE, Tail, &Tail[2]);   // 立即路径：两张表都不锁、令牌为 0
      }
      St = STATUS_SUCCESS;
    }
    if (St != STATUS_SUCCESS) {
      // 只有这条没写进缓冲（RkgPgEmit 失败时一字节不写）：两张表的锁在这里结束。本次调用此前已写进缓冲的 range 不结束，
      // 它们随当前缓冲照常提交执行（理由与 WDK 原文同 RkgPgBuildUpdate），下一次调用从 MultipassOffset = R 续写。
      (VOID)RkgPgPtUnlock(Dev, Tail[2]);
      (VOID)RkgPgPtUnlock(Dev, Tail[3]);
      if (St == STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER) {
        A->MultipassOffset = R;
        RkgDiagCountPg(Dev, RKG_PGC_INSUFFICIENT);
      }
      return St;
    }
    if (Pending) {                                   // 同 UPDATE：按操作数只记一次
      Pending = FALSE;
      GpuLog('I', "pg copy_pte: %u ranges", C->NumRanges);
    }
  }
  A->MultipassOffset = 0;
  return STATUS_SUCCESS;
}

// 生成 FLUSH_TLB 的记录：记录路径写一条（保序），立即路径当场执行。记录带 hProcess（执行时 → VM → 是否占 AS）。
static NTSTATUS
RkgPgBuildFlushTlb (_In_ PGPU_DEVICE Dev, _Inout_ DXGKARG_BUILDPAGINGBUFFER *A)
{
  const DXGK_BUILDPAGINGBUFFER_FLUSHTLB *F = &A->FlushTlb;
  RKG_PAGING_REC Hdr;
  NTSTATUS       St;

  RtlZeroMemory(&Hdr, sizeof(Hdr));
  Hdr.Op = RKG_POP_FLUSH_TLB;
  Hdr.hProcess = F->hProcess;
  Hdr.StartIndex = F->RootPageTableAddress.SegmentOffset;
  Hdr.Num = (F->EndVirtualAddress > F->StartVirtualAddress) ? F->EndVirtualAddress - F->StartVirtualAddress : 0;
  Hdr.FirstPteVirtualAddress = F->StartVirtualAddress;
  Hdr.DriverProtection = F->RootPageTableAddress.SegmentId;
  if (A->pDmaBuffer == NULL || A->pDmaBufferPrivateData == NULL) {
    // 立即路径没有分页包可压：RKG_PG_ST_WAIT_RESET 不交给 dxgkrnl（入口仅返返回 SUCCESS 或缓冲不足），失败已记日志
    RkgDiagCountPg(Dev, RKG_PGC_IMMEDIATE);
    (VOID)RkgPgExecFlush(Dev, &Hdr);
    return STATUS_SUCCESS;
  }
  St = RkgPgEmit(Dev, A, &Hdr, NULL, 0, NULL, 0);
  if (St == STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER) {
    RkgDiagCountPg(Dev, RKG_PGC_INSUFFICIENT);
  }
  return St;
}



// 栅栏映射（HWQ 进度栅栏）用的页表走查助手：下面三个纯函数按分页进程的页表把 GPU VA 换成物理地址。

typedef struct _RKG_PG_VIRT {
  ULONG64                Root;                       // 分页进程根表 PA（0 = 不知道，不能走表）
  PHYSICAL_MEMORY_RANGE *Ram;                        // MmGetPhysicalMemoryRanges 的表（读物理页前核对）
  ULONG64                Leaf;                       // 叶表缓存：最近读过的叶表 PA（0 = 空）
  ULONG64                Pte[RKG_PG_PT_ENTRIES];     // 该叶表整页（512 × 8 B，同一 2 MiB 区复用）
} RKG_PG_VIRT;

// [Pa, Pa+Bytes) 整段在 Windows 管的物理内存里才读：描述符可能指向 MMIO 或保留区，读安全区会外部中止（同 escape.c 的走表）。
static BOOLEAN
RkgPgPaIsRam (_In_ const PHYSICAL_MEMORY_RANGE *Ram, _In_ ULONG64 Pa, _In_ ULONG Bytes)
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
static BOOLEAN
RkgPgReadPhys (_In_ const RKG_PG_VIRT *C, _In_ ULONG64 Pa, _Out_writes_bytes_(Bytes) PVOID Buf, _In_ ULONG Bytes)
{
  MM_COPY_ADDRESS Src;
  SIZE_T          Got = 0;

  if (Bytes == 0 || (Pa & 7u) != 0 || (Pa & (RKG_PAGE_SIZE - 1)) + Bytes > RKG_PAGE_SIZE ||
      Pa >= MCUPT_OA_LIMIT || !RkgPgPaIsRam(C->Ram, Pa, Bytes)) {
    return FALSE;
  }
  RtlZeroMemory(&Src, sizeof(Src));
  Src.PhysicalAddress.QuadPart = (LONGLONG)Pa;
  return (BOOLEAN)(NT_SUCCESS(MmCopyMemory(Buf, Src, Bytes, MM_COPY_MEMORY_PHYSICAL, &Got)) && Got == Bytes);
}

// 一个 GPU VA（48 位、4 级 × 9 位）→ 物理地址。叶表按页缓存：同一 2 MiB 区的连续页只读一次表页。
static BOOLEAN
RkgPgVirtToPa (_Inout_ RKG_PG_VIRT *C, _In_ ULONG64 Va, _Out_ ULONG64 *Pa)
{
  ULONG64 Table;
  ULONG64 Desc;
  ULONG   Idx;
  ULONG   Lvl;

  *Pa = 0;
  if (C->Root == 0 || Va >= MCUPT_IA_LIMIT) {
    return FALSE;
  }
  Table = C->Root;
  for (Lvl = 0; Lvl + 1 < RKG_PG_LEVELS; Lvl++) {     // 根 → 第 2 级 → 第 1 级（下标位见 escape.c 的走表）
    Idx = (ULONG)((Va >> (39u - 9u * Lvl)) & (ULONG64)(RKG_PG_PT_ENTRIES - 1));
    if (!RkgPgReadPhys(C, Table + (ULONG64)Idx * 8u, &Desc, (ULONG)sizeof(Desc)) ||
        (Desc & MCUPT_DESC_TYPE_MASK) != MCUPT_DESC_TABLE) {
      return FALSE;
    }
    Table = Desc & MCUPT_PA_MASK;
    if (Table == 0) {
      return FALSE;
    }
  }
  if (C->Leaf != Table) {
    C->Leaf = 0;                                     // 读失败时不能让旧缓存配新表 PA
    if (!RkgPgReadPhys(C, Table, C->Pte, (ULONG)sizeof(C->Pte))) {
      return FALSE;
    }
    C->Leaf = Table;
  }
  Idx = (ULONG)((Va >> 12) & (ULONG64)(RKG_PG_PT_ENTRIES - 1));
  Desc = C->Pte[Idx];
  if ((Desc & MCUPT_DESC_TYPE_MASK) != MCUPT_DESC_TABLE) {
    return FALSE;                                    // 无效项或大页（GPUMMUCAPS 不报大页）
  }
  *Pa = (Desc & MCUPT_PA_MASK) | (Va & (RKG_PAGE_SIZE - 1));
  return TRUE;
}



// =====================================================================================================================
// 3.3 系统上下文硬件队列的进度栅栏写地址：本驱动不建映射
//   本驱动的系统队列提交由 CPU 执行，写栅栏需要一个内核可写地址。地址只有两个来源：提交给的
//   （DXGKARG_SUBMITCOMMAND 的 HwQueueProgressFenceCpuVirtualAddress / 分页包栅栏的两个地址）与建队列给的
//   （DXGKARG_CREATEHWQUEUE 的 CPU 映射）。系统上下文上建队列不给 CPU 映射 [SDK: shared/d3dkmddi.h]，此时只能按 GPU VA
//   走分页进程页表换成物理页再自己建映射。
//   本驱动不做这份映射：那一页属于系统为 monitored fence 建的分配，不是本驱动的页，执行时只有 PTE 里的物理地址 ——
//   MmProbeAndLockPages 要一个这些页的内核 VA（MmGetVirtualForPhysical 在 ARM64 上给的是用户进程地址），MmCopyMemory 能按
//   物理地址读、没有按物理地址写的入口，MmAllocateMdlForIoSpace / MmMapIoSpaceEx 一类按物理地址建映射的做法在本仓库的参考
//   集里没有对普通内存的依据。于是只剩"手工填 PFN + 借 MDL_PAGES_LOCKED"一条：Driver Verifier 按 0xC4/0x85
//   （"MmMapLockedPages called to map, but the caller hasn't locked down the MDL pages"）判违例，页在换算与映射之间被回收
//   时还是写已释放的页，所以这条也去掉了。要恢复这份映射，得让栅栏页归本驱动（自管系统内存段 + 驱动自己的 MDL），或由系统
//   在系统上下文上也给出 CPU 映射。开发板上没有走到这里：进度栅栏对象都带 CPU 映射（每个队列建队列那一行都有 cpu 地址），
//   本函数因此只回拒绝原因，写地址由提交提供。
// =====================================================================================================================

// 拒绝建映射，*Why 给原因，*MdlOut / *PaOut 清零。签名与返回约定与以前一样：调用方（hwq.c 的建队列、submit.c 的
// RkgHwqSysFenceResolve 补建）本来就按"没建成"处理，写地址改由提交提供。
_IRQL_requires_(PASSIVE_LEVEL) PVOID
RkgPagingFenceMap (_In_opt_ PRKG_PROCESS P, _In_ ULONG64 GpuVa, _Out_ PMDL *MdlOut, _Out_ ULONG64 *PaOut,
                   _Out_ PCSTR *Why)
{
  (VOID)P;

  *MdlOut = NULL;
  *PaOut = 0;
  if ((GpuVa & 7ull) != 0ull) {
    // 防御：栅栏写走 64 位比较交换（hwq.c 的 RkgHwqFenceRaise），ARM64 上非对齐原子写触发对齐异常直接蓝屏。提交判定
    // （RkgHwqSysSubmitPlanVa）已按对齐拒绝，这里再挡一道独立报出。
    *Why = "the fence GPU VA is not 8-byte aligned";
    return NULL;
  }
  *Why = "the progress fence page belongs to the system's monitored fence allocation and this driver has no address to lock "
         "it with, so it builds no mapping (a borrowed MDL_PAGES_LOCKED mapping is what verifier 0xC4/0x85 rejects); the "
         "write address has to come from the submission or from the queue's CPU mapping";
  return NULL;
}

// 释放映射并放掉 MDL。本驱动不再建这份映射（见上一节），保留本函数给 hwq.c 建队列与 submit.c 补建两条调用路径收尾：
// 任一参数为 NULL 时不做动作，因此现在恒为空操作。系统 VA 的 MmUnmapLockedPages 不高于 DISPATCH。
VOID
RkgPagingFenceUnmap (_In_opt_ PVOID Va, _In_opt_ PMDL Mdl)
{
  if (Va != NULL && Mdl != NULL) {
    MmUnmapLockedPages(Va, Mdl);
  }
  if (Mdl != NULL) {
    IoFreeMdl(Mdl);
  }
}

// ---- 按进程页表读 GPU 内存（CS 致命错误的命令流转储用，submit.c 的 RkgSchedPfDumpRun） ----------------------------------
// 与上面的栅栏映射共用页表走查（RkgPgVirtToPa）与按物理地址读（RkgPgReadPhys：MmCopyMemory + MM_COPY_MEMORY_PHYSICAL）。
// 不建 CPU 映射：用户分配的 CPU 映射是写合并，再建一个缓存属性不同的映射会形成属性别名；MmCopyMemory 读物理内存不留映射。
// 根表取法：SetRootPageTable 给的 RootPa，没给过时用根级 UPDATE 的观察值。只 PASSIVE（MmGetPhysicalMemoryRanges 与
// MmCopyMemory 的要求）。
// 调用者保证 P 在 Open 到 Close 之间有效（持该进程 VM 的引用：VM 的最后一个引用才释放进程对象）。

// 建走查上下文。失败返返回 NULL，*Why 是原因（英文，进日志）。
_IRQL_requires_(PASSIVE_LEVEL) PVOID
RkgPagingGpuReadOpen (_In_ PRKG_PROCESS P, _Out_ PCSTR *Why)
{
  PHYSICAL_MEMORY_RANGE *Ram;
  RKG_PG_VIRT           *C;
  ULONG64                Root;

  *Why = "ok";
  if (P->Magic != RKG_PROCESS_MAGIC || P->Vm == NULL) {
    *Why = "the process is destroyed or has no VM";
    return NULL;
  }
  Root = P->Vm->RootPa;                              // 无锁读：竞态无害
  if (Root == 0) {
    Root = P->RootPaSeen;
  }
  if (Root == 0) {
    *Why = "unknown root page table";
    return NULL;
  }
  Ram = MmGetPhysicalMemoryRanges();
  if (Ram == NULL) {
    *Why = "no physical memory map";
    return NULL;
  }
  C = ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*C), RKG_POOL_TAG);   // 已清零
  if (C == NULL) {
    ExFreePool(Ram);
    *Why = "no memory for the page-table walk";
    return NULL;
  }
  C->Root = Root & MCUPT_PA_MASK;
  C->Ram = Ram;
  return C;
}

// 从 Va 起读 Bytes 字节到 Buf，逐页换算物理地址。返回读到的字节数：遇到第一页没有映射（或不在物理内存表里）就停，
// 返返回值即"从这一页起读不到"的偏移。Va 与 Bytes 要 8 字节对齐，否则返回 0。
_IRQL_requires_(PASSIVE_LEVEL) ULONG
RkgPagingGpuRead (_In_ PVOID Walk, _In_ ULONG64 Va, _Out_writes_bytes_(Bytes) PVOID Buf, _In_ ULONG Bytes)
{
  RKG_PG_VIRT *C = (RKG_PG_VIRT *)Walk;
  ULONG        Done = 0;

  if ((Va & 7ull) != 0 || (Bytes & 7u) != 0) {
    return 0;
  }
  while (Done < Bytes) {
    ULONG64 Cur = Va + Done;
    ULONG64 Pa;
    ULONG   Chunk = (ULONG)(RKG_PAGE_SIZE - (Cur & (RKG_PAGE_SIZE - 1)));

    if (Chunk > Bytes - Done) {
      Chunk = Bytes - Done;
    }
    if (!RkgPgVirtToPa(C, Cur, &Pa) || !RkgPgReadPhys(C, Pa, (PUCHAR)Buf + Done, Chunk)) {
      break;
    }
    Done += Chunk;
  }
  return Done;
}

// 放走查上下文。NULL 时不做动作。
_IRQL_requires_(PASSIVE_LEVEL) VOID
RkgPagingGpuReadClose (_In_opt_ PVOID Walk)
{
  RKG_PG_VIRT *C = (RKG_PG_VIRT *)Walk;

  if (C != NULL) {
    ExFreePool(C->Ram);
    ExFreePool(C);
  }
}

// 遍历该进程页表的全部有效叶项（用户分配与内核对象预留区都挂在同一棵页表下），按 GPU VA 递增的次序把每一页读出来
// 交给 Cb（Words 是 512 个小端字，只在回调期间有效）。页错误的现场扫描用（vm.c 的 RkgVmPfScan）。无参考：panthor 的
// 页错误处理不读内存。
// 读法同 RkgPagingGpuRead：表页与数据页都按物理地址读，不建 CPU 映射；描述符指向的地址不在物理内存表里时跳过。
// 页表归 VidMm，遍历期间它可能在改表：读到的是某一时刻的表项，读出的页可能刚被解除映射，只影响诊断输出的准确性。
// 至多读 MaxPages 页，到了上限就停并置 *Truncated。返回读过的页数。只 PASSIVE，调用者不持自旋锁。
_IRQL_requires_(PASSIVE_LEVEL) ULONG
RkgPagingGpuScan (_In_ PVOID Walk, _In_ ULONG MaxPages, _In_ RKG_PG_SCAN_CB Cb, _In_opt_ PVOID Arg, _Out_ PBOOLEAN Truncated)
{
  RKG_PG_VIRT *C = (RKG_PG_VIRT *)Walk;
  ULONG64     *T;                                    // 三级表页与一页数据：4 × 4 KiB
  ULONG64     *Page;
  ULONG        Pages = 0;
  ULONG        I[RKG_PG_LEVELS];

  *Truncated = FALSE;
  if (C == NULL || C->Root == 0) {
    return 0;
  }
  T = (ULONG64 *)ExAllocatePool2(POOL_FLAG_NON_PAGED, (SIZE_T)(4u * RKG_PAGE_SIZE), RKG_POOL_TAG);
  if (T == NULL) {
    return 0;
  }
  Page = T + 3u * RKG_PG_PT_ENTRIES;
  if (!RkgPgReadPhys(C, C->Root, T, (ULONG)RKG_PAGE_SIZE)) {
    ExFreePoolWithTag(T, RKG_POOL_TAG);
    return 0;
  }
  for (I[0] = 0; I[0] < RKG_PG_PT_ENTRIES; I[0]++) {
    ULONG64 D0 = T[I[0]];

    if ((D0 & MCUPT_DESC_TYPE_MASK) != MCUPT_DESC_TABLE || (D0 & MCUPT_PA_MASK) == 0 ||
        !RkgPgReadPhys(C, D0 & MCUPT_PA_MASK, T + RKG_PG_PT_ENTRIES, (ULONG)RKG_PAGE_SIZE)) {
      continue;
    }
    for (I[1] = 0; I[1] < RKG_PG_PT_ENTRIES; I[1]++) {
      ULONG64 D1 = T[RKG_PG_PT_ENTRIES + I[1]];

      if ((D1 & MCUPT_DESC_TYPE_MASK) != MCUPT_DESC_TABLE || (D1 & MCUPT_PA_MASK) == 0 ||
          !RkgPgReadPhys(C, D1 & MCUPT_PA_MASK, T + 2u * RKG_PG_PT_ENTRIES, (ULONG)RKG_PAGE_SIZE)) {
        continue;
      }
      for (I[2] = 0; I[2] < RKG_PG_PT_ENTRIES; I[2]++) {
        ULONG64 D2 = T[2u * RKG_PG_PT_ENTRIES + I[2]];

        if ((D2 & MCUPT_DESC_TYPE_MASK) != MCUPT_DESC_TABLE || (D2 & MCUPT_PA_MASK) == 0) {
          continue;                                  // 无效项或大页（GPUMMUCAPS 不报大页）
        }
        C->Leaf = 0;                                 // 叶表缓存与 RkgPgVirtToPa 共用：读失败时不留旧内容配新地址
        if (!RkgPgReadPhys(C, D2 & MCUPT_PA_MASK, C->Pte, (ULONG)sizeof(C->Pte))) {
          continue;
        }
        C->Leaf = D2 & MCUPT_PA_MASK;
        for (I[3] = 0; I[3] < RKG_PG_PT_ENTRIES; I[3]++) {
          ULONG64 D3 = C->Pte[I[3]];

          if ((D3 & MCUPT_DESC_TYPE_MASK) != MCUPT_DESC_TABLE) {
            continue;
          }
          if (Pages >= MaxPages) {
            *Truncated = TRUE;
            ExFreePoolWithTag(T, RKG_POOL_TAG);
            return Pages;
          }
          if (RkgPgReadPhys(C, D3 & MCUPT_PA_MASK, Page, (ULONG)RKG_PAGE_SIZE)) {
            Cb(Arg, ((ULONG64)I[0] << 39) | ((ULONG64)I[1] << 30) | ((ULONG64)I[2] << 21) | ((ULONG64)I[3] << 12), Page);
            Pages++;
          }
        }
      }
    }
  }
  ExFreePoolWithTag(T, RKG_POOL_TAG);
  return Pages;
}



// =====================================================================================================================
// 4. 进程对象与自管叶表
// =====================================================================================================================

// 分配本进程的自管叶表：预留成功后一次分好 RKG_RESV_LEAVES 张（gem.c 表页缓存：WC、64 KiB 块按页发、PA < 2^40、发出前
// 已清零；WC 不进缓存 → 叶表 PTE 写后无需 DC 清理）并建区内 VA 分配器。任一张失败 → 已分的全部归还、LeafCount = 0、
// 不建分配器（进程照建、标"不可建内核对象"【推断】）、'E' + leaf_fail。算术：128 张 × 2 MiB = 256 MiB；128 × 4 KiB =
// 512 KiB/进程（表页缓存按 64 KiB 块要 = 8 块）。
// 成功后再多分 1 张表页当本进程自管的 level-1 表，把预留区的 128 项预写成自管叶表的描述符（level-1 表内下标 = 预留区
// 起点在本级 1 GiB 覆盖区里的 2 MiB 段号；其余项保持清零后的 0）。此后内容不变（叶表 PA 只读）。
// 预留区跨 1 GiB 边界（一张 level-1 表装不下 128 项；开发板实测起点 0x200000，不会发生）或这张页分配失败 →
// KmdL1Pa = 0 + 'E'，RkgPgExecUpdate 的 Level 2 分支退回脱链识别。WC 写 + dsb 即可见，不做 DC 清理（同叶表口径，上注）。
static VOID
RkgPgLeavesAlloc (_In_ PGPU_DEVICE Dev, _Inout_ RKG_PROCESS_X *X)
{
  PRKG_PROCESS P = &X->P;
  PVOID        Cpu = NULL;
  ULONG64      Pa = 0;
  NTSTATUS     St = STATUS_SUCCESS;
  ULONG        i;

  for (i = 0; i < RKG_RESV_LEAVES; i++) {
    St = RkgTablePageAlloc(RkgEng(Dev), &Cpu, &Pa);
    if (!NT_SUCCESS(St)) {
      break;
    }
    P->LeafCpu[i] = (volatile ULONG64 *)Cpu;
    P->LeafPa[i] = Pa;
  }
  if (i < RKG_RESV_LEAVES) {
    while (i-- > 0) {
      RkgTablePageFree(RkgEng(Dev), (PVOID)(ULONG_PTR)P->LeafCpu[i], P->LeafPa[i]);
      P->LeafCpu[i] = NULL;
      P->LeafPa[i] = 0;
    }
    RkgDiagCountPg(Dev, RKG_PGC_LEAF_FAIL);
    GpuLog('E', "pg create_process %p: KMD leaf table allocation failed 0x%08x; process kept, no CSF kernel objects possible", P, St);
    return;
  }
  RkgDiagAddPg(Dev, RKG_PGC_LEAF_ALLOC, (LONG)RKG_RESV_LEAVES);
  P->LeafCount = RKG_RESV_LEAVES;
  VaAllocInit(&X->Kva, P->ResvStart, P->ResvStart + P->ResvSize);
  P->ResvVaAlloc = &X->Kva;
  if (((P->ResvStart & (RkgPgCoverage(2u) - 1)) + P->ResvSize) <= RkgPgCoverage(2u)) {
    PVOID   Cpu1 = NULL;
    ULONG64 Pa1 = 0;
    ULONG   Base;

    St = RkgTablePageAlloc(RkgEng(Dev), &Cpu1, &Pa1);
    if (NT_SUCCESS(St)) {
      Base = (ULONG)((P->ResvStart & (RkgPgCoverage(2u) - 1)) >> 21);
      for (i = 0; i < RKG_RESV_LEAVES; i++) {
        ((volatile ULONG64 *)Cpu1)[Base + i] = MCUPT_DESC_TABLE | (P->LeafPa[i] & MCUPT_PA_MASK);
      }
      GpuBarrier();                                // dsb sy：预填的描述符先于将来执行路径的改写可见
      P->KmdL1Cpu = (volatile ULONG64 *)Cpu1;
      P->KmdL1Pa = Pa1;
    } else {
      GpuLog('E', "pg create_process %p: KMD level-1 table allocation failed 0x%08x (level-2 relink disabled; unlink fallback)",
             P, St);
    }
  } else {
    GpuLog('E', "pg create_process %p: reservation [%llx, %llx) crosses a 1 GiB boundary; no KMD level-1 table (unlink fallback)",
           P, P->ResvStart, P->ResvStart + P->ResvSize);
  }
}

/* 释放进程对象及其叶表（render.h 声明了"paging.c 段"）。只由 vm.c 的 RkgVmRelease（该进程 VM 的最后一个引用）调——
 * 此时 DestroyProcess 已摘下进程、内核对象都已解映射，叶表不再被任何路径读写。
 * 预留区本身随进程由 VidMm 回收（内核驱动不归还）。自管的 level-1 表页一并归还。 */
_IRQL_requires_(PASSIVE_LEVEL)
VOID RkgProcessRelease(_In_ PRKG_PROCESS Process)
{
  RKG_PROCESS_X *X = CONTAINING_RECORD(Process, RKG_PROCESS_X, P);
  PGPU_DEVICE    Dev = Process->Dev;
  PRKG_PROCESS   Worker = Process->VmWorker;     // 来宾对象持的登记引用：本对象释放之后放
  ULONG          Freed = 0;
  BOOLEAN        L1Freed = FALSE;
  ULONG          i;

  if (Process->KmdL1Cpu != NULL) {
    RkgTablePageFree(RkgEng(Dev), (PVOID)(ULONG_PTR)Process->KmdL1Cpu, Process->KmdL1Pa);
    Process->KmdL1Cpu = NULL;
    Process->KmdL1Pa = 0;
    L1Freed = TRUE;
  }
  for (i = 0; i < RKG_RESV_LEAVES; i++) {
    if (Process->LeafCpu[i] != NULL) {
      RkgTablePageFree(RkgEng(Dev), (PVOID)(ULONG_PTR)Process->LeafCpu[i], Process->LeafPa[i]);
      Process->LeafCpu[i] = NULL;
      Freed++;
    }
  }
  if (Freed != 0) {
    RkgDiagAddPg(Dev, RKG_PGC_LEAF_FREE, (LONG)Freed);
  }
  GpuLog('D', "pg process %p released: %u KMD leaf tables%s freed", Process, Freed,
         L1Freed ? " + the KMD level-1 table" : "");
  // 虚拟机的清理汇总行——每台一行，判定是 vmpolicy.h 的 RkgPvVmCleanupSummaryEmit。写在工作者进程对象释放（它自己的
  // VM 与全部登记来宾对象的引用归零）时：来宾进程与组的收尾此时都已发生，计数完整。语义与上板判据见
  // docs/virtualization/kmd-pv/fault-cleanup/design.md；宿主进程对象与没收下的工作者进程不写。
  if (RkgPvVmCleanupSummaryEmit((Process->VmWorkerProcess != 0) ? 1u : 0u, (ReadAcquire(&Process->VmRecorded) != 0) ? 1u : 0u,
                                (Process->VmSummaryDone != 0) ? 1u : 0u) != 0u) {
    ULONG64 T0 = (ULONG64)Process->VmCleanupT0;

    (VOID)InterlockedExchange(&Process->VmSummaryDone, 1);
    GpuLog('I', "pg vm cleanup: vm " RKG_GUID_FMT " worker %p: guest processes destroyed %ld, "
           "groups terminated %ld, groups left %ld, %llu us", RKG_GUID_ARGS(Process->VmGuid), Process, Process->VmGuestsGone,
           Process->VmGroupsTerm, Process->VmGroupsLeft, (T0 != 0) ? GpuNowUs() - T0 : 0);
  }
  Process->Magic = 0;
  Process->ResvVaAlloc = NULL;
  ExFreePoolWithTag(X, RKG_POOL_TAG);
  // 来宾对象最终释放：放登记时取的工作者对象引用（RkgPvVmLifeAction 的 GUEST_RELEASE）。可能是工作者对象的最后一个
  // 引用，它在这里释放并写清理汇总行。登记只指向更早建的对象，不会成环；工作者对象自己不是来宾时递归只有一层。
  if ((RkgPvVmLifeAction(RKG_PV_LIFE_GUEST_RELEASE, (Worker != NULL) ? 1u : 0u, 0u, 0u) & RKG_PV_LIFE_A_WORKER_PUT) != 0u) {
    RkgProcessPut(Worker);
  }
}

// ---- 虚拟机退出清理（fault-cleanup） ---------------------------------------------------------------------------------
// 来宾与工作者进程对象的生存期按"引用归持有者"：规则是 vmpolicy.h 的 RkgPvVmLifeAction（四种事件各做哪些动作），
// 下面四个函数（登记、来宾销毁、工作者销毁、来宾最终释放在 RkgProcessRelease 末尾）只按它的返返回值动作。
// 锁：工作者对象的 ProcessLock（L4）只护 VmGuestList 的挂摘与快照；持它时不取 HwGate 与 SchedLock，组终止
// （RkgGroupsOfVmTerminate：HwGate 共享 → SchedLock）都在放锁之后做。计数字段只用 Interlocked 操作，不需要锁。

/* 进程对象引用。持有者：本进程 VM 一个（vm.c 的 RkgVmRelease 放）+ 每个登记的来宾进程对象一个（来宾对象最终释放时
 * 放）。归零 → RkgProcessRelease（虚拟机工作者进程对象在那里写清理汇总行）。Get 任意 IRQL；Put 在 PASSIVE
 *（RkgProcessRelease 要放叶表）。 */
VOID RkgProcessGet(_In_ PRKG_PROCESS Process)
{
  InterlockedIncrement(&Process->Ref);
}

_IRQL_requires_(PASSIVE_LEVEL)
VOID RkgProcessPut(_In_ PRKG_PROCESS Process)
{
  if (Process != NULL && InterlockedDecrement(&Process->Ref) == 0) {
    RkgProcessRelease(Process);
  }
}

/* 清理用时起点：第一个销毁路径事件（来宾或工作者进程销毁，先到者）的时刻（GpuNowUs）。0 = 还没有；
 * InterlockedCompareExchange64 只写第一次，之后的销毁不改。 */
static VOID
RkgPvVmCleanupT0 (_In_ PRKG_PROCESS Worker)
{
  ULONG64 T0 = GpuNowUs();

  (VOID)InterlockedCompareExchange64(&Worker->VmCleanupT0, (LONG64)T0, 0);
}

/* 来宾进程 CreateProcess 时登记（GUEST_REGISTER）：在工作者对象的 ProcessLock 内核它还活着（Magic 仍是活值），
 * 挂到 VmGuestList、取一个引用、写 Process->VmWorker。调用处在 VM 簿记建成之后、句柄交回系统之前：从这里起
 * CreateProcess 没有会失败的路径，不需要回滚，别的路径也还看不到本对象，VmWorker 写一次即不再变。
 * 句柄不认识、不是工作者进程或工作者已销毁时不登记，VmWorker 留 NULL，本进程判不出所属虚拟机。
 * 不认识的句柄经 RkgPgProc 只比对 magic：系统给的是同一适配器上仍存在的工作者进程句柄。PASSIVE。 */
_IRQL_requires_(PASSIVE_LEVEL)
static VOID
RkgProcessVmWorkerRegister (_In_ PRKG_PROCESS Process, _In_opt_ HANDLE hKmdVmWorker)
{
  PRKG_PROCESS W;
  uint32_t     Act;

  if (hKmdVmWorker == NULL) {
    return;
  }
  W = RkgPgProc(hKmdVmWorker);
  if (W == NULL || W->VmWorkerProcess == 0) {
    return;
  }
  RkgLockAcquire(&W->ProcessLock);
  Act = RkgPvVmLifeAction(RKG_PV_LIFE_GUEST_REGISTER, 0u, 0u, (W->Magic == RKG_PROCESS_MAGIC) ? 1u : 0u);
  if ((Act & RKG_PV_LIFE_A_LINK) != 0u) {
    InsertTailList(&W->VmGuestList, &Process->VmWorkerLink);
    InterlockedIncrement(&W->VmGuestCount);
    Process->VmWorker = W;
  }
  if ((Act & RKG_PV_LIFE_A_WORKER_GET) != 0u) {
    RkgProcessGet(W);                                // 登记引用：本对象最终释放时放（RkgProcessRelease）
  }
  RkgLockRelease(&W->ProcessLock);
}

/* 来宾进程销毁（GUEST_DESTROY；RkgDxgkDestroyProcess 调，先于 VM 收尾，P 的 Magic 已是 DEAD）：
 *   1. 登记过的：起点计时（T0 只写第一次）；
 *   2. 终止本进程的全部组（group.c 的 RkgGroupsOfVmTerminate：在槽与否、有无在途作业都收，不等 GPU 自己做完；
 *      终止计数经杀组路径的 RkgProcessVmNoteGroupTerm 落在工作者进程对象上）；
 *   3. 登记过的：在工作者对象的 ProcessLock 内摘链，VmGuestCount 减一、VmGuestsGone 加一。
 * 不放登记引用：它归来宾对象，最终释放时放。W 的内存由这个引用保活，本函数对 W 的访问不需要另取引用。
 * 工作者进程已先销毁时同样摘链（工作者的清理不摘），计数仍然落在 W 上。PASSIVE，调用者不持锁。 */
static VOID
RkgPvVmGuestTeardown (_In_ PRKG_PROCESS P)
{
  PRKG_PROCESS W = P->VmWorker;
  uint32_t     Act = RkgPvVmLifeAction(RKG_PV_LIFE_GUEST_DESTROY, (W != NULL) ? 1u : 0u, 0u, 0u);

  if ((Act & RKG_PV_LIFE_A_UNLINK) != 0u) {
    RkgPvVmCleanupT0(W);
  }
  if ((Act & RKG_PV_LIFE_A_TERM_GROUPS) != 0u && P->Vm != NULL) {
    RkgGroupsOfVmTerminate(P->Vm->Eng, P->Vm);
  }
  if ((Act & RKG_PV_LIFE_A_UNLINK) != 0u) {
    RkgLockAcquire(&W->ProcessLock);
    RemoveEntryList(&P->VmWorkerLink);
    InitializeListHead(&P->VmWorkerLink);
    InterlockedDecrement(&W->VmGuestCount);
    InterlockedIncrement(&W->VmGuestsGone);
    RkgLockRelease(&W->ProcessLock);
  }
}

/* 工作者进程销毁（WORKER_CLEANUP；RkgDxgkDestroyProcess 调，先于 VM 收尾，W 的 Magic 已是 DEAD）：虚拟机这时整体
 * 不存在了，把它名下仍登记、还没进入自己销毁的来宾的组一并终止。终止计数经杀组路径落在本对象上，清理汇总行在
 * 本对象释放时写。不摘链、不改来宾的 VmWorker、不放来宾的登记引用：这三样都归来宾自己的销毁与释放。
 * 快照在 ProcessLock 内给每个来宾的 VM 取一个临时引用（VM 持来宾对象的引用，锁外终止组期间两者都不消失），
 * 终止之后放掉。在链上的来宾一定还没走到自己的摘链，它的 VM 引用此刻至少还有进程持的那一个，取引用安全。
 * 已进入自己销毁的来宾（Magic 已是 DEAD）由它自己的销毁终止组，这里跳过；两边同时终止同一组时由 SchedLock
 * 串行、组的 Destroyed 守卫保证只收一次。PASSIVE，调用者不持锁。 */
#define RKG_PV_VM_GUEST_SNAP 16u

static VOID
RkgPvVmWorkerCleanup (_In_ PRKG_PROCESS W)
{
  RKG_VM      *Vms[RKG_PV_VM_GUEST_SNAP];
  PLIST_ENTRY  E;
  ULONG        N = 0, More = 0, i;

  RkgPvVmCleanupT0(W);
  RkgLockAcquire(&W->ProcessLock);
  for (E = W->VmGuestList.Flink; E != &W->VmGuestList; E = E->Flink) {
    PRKG_PROCESS G = CONTAINING_RECORD(E, RKG_PROCESS, VmWorkerLink);
    uint32_t     Act = RkgPvVmLifeAction(RKG_PV_LIFE_WORKER_CLEANUP, 1u,
                                         (G->Magic == RKG_PROCESS_MAGIC && G->Vm != NULL) ? 1u : 0u, 0u);

    if ((Act & RKG_PV_LIFE_A_GUEST_VM_TEMP) == 0u) {
      continue;
    }
    if (N < RKG_PV_VM_GUEST_SNAP) {
      RkgVmGet(G->Vm);
      Vms[N++] = G->Vm;
    } else {
      More++;                                        // 超出快照容量的来宾：组由它们自己的销毁路径收（计数仍然）
    }
  }
  RkgLockRelease(&W->ProcessLock);
  for (i = 0; i < N; i++) {
    RkgGroupsOfVmTerminate(Vms[i]->Eng, Vms[i]);
    RkgVmPut(Vms[i]);                                // 临时引用；可能是来宾 VM 的最后一个（来宾已在别的线程销毁完）
  }
  if (More != 0) {
    GpuLog('W', "pg vm cleanup: worker %p: %lu registered guest process(es) beyond the %u snapshot; their groups are "
           "terminated by their own destroy path", W, More, (ULONG)RKG_PV_VM_GUEST_SNAP);
  }
}

/* 组终止计入所属虚拟机的清理计数（render.h 的声明写了调用约束）。Guest->VmWorker 由 Guest 的登记引用保活，
 * 工作者进程已销毁时照样计：汇总行在工作者对象释放时写，那时 Guest 已释放，计数早已落定。 */
ULONG RkgProcessVmNoteGroupTerm(_In_opt_ PRKG_PROCESS Guest, _In_ ULONG State0, _In_ BOOLEAN LeftOnSlot)
{
  ULONG        Kind = RkgPvVmGroupTermKind(State0, LeftOnSlot ? 1u : 0u);
  PRKG_PROCESS W = (Guest != NULL && Guest->VmProcess != 0) ? Guest->VmWorker : NULL;

  if (W != NULL && Kind == RKG_PV_GROUP_TERM_LEFT) {
    InterlockedIncrement(&W->VmGroupsLeft);
  } else if (W != NULL && Kind == RKG_PV_GROUP_TERM_DONE) {
    InterlockedIncrement(&W->VmGroupsTerm);
  }
  return Kind;
}

/* 预留区的 128 张叶表是否全部链接（只读查询，render.h 声明了"paging.c 段"）。无锁快照：LinkedMask 是原子量，进程对象在 DestroyProcess 前一直有效。 */
BOOLEAN RkgProcessResvLinked(_In_opt_ HANDLE hKmdProcess)
{
  PRKG_PROCESS P = RkgPgProc(hKmdProcess);
  ULONG64      N;
  ULONG        i;

  if (P == NULL || P->LeafCount != RKG_RESV_LEAVES) {
    return FALSE;
  }
  // 位数组逐字比；叶表张数 = 预留区 / 2 MiB（恒 RKG_RESV_LEAVES = 128，最后一个字可能不满时只比低位）
  N = P->ResvSize / RKG_RESV_LEAF_SPAN;
  for (i = 0; i < RKG_RESV_MASK_WORDS && N != 0; i++) {
    ULONG Want = (N >= 32u) ? 0xFFFFFFFFu : ((1u << (ULONG)N) - 1u);

    if (((ULONG)P->LinkedMask[i] & Want) != Want) {
      return FALSE;
    }
    N = (N >= 32u) ? N - 32u : 0;
  }
  return TRUE;
}

/* hKmdProcess → RKG_PROCESS（核对 magic；不加引用）。render.h 声明了"paging.c 段"。 */
PRKG_PROCESS RkgProcessFromHandle(_In_opt_ HANDLE hKmdProcess)
{
  return RkgPgProc(hKmdProcess);
}

/* 虚拟机数据（vm-data）：由来宾进程对象取所属虚拟机的记录（Escape 限制、故障归属与退出清理共用的入口）。
 * 判定组合在 vmpolicy.h 的 RkgPvVmResolve；这里只取数：
 *   1. 来宾进程对象要带 VirtualMachineProcess，且登记到了工作者进程对象（VmWorker 非 NULL）；
 *   2. 工作者进程对象要带 VirtualMachineWorkerProcess（登记时已核过，这里再核一次，输入与纯函数一致）；
 *   3. 工作者进程对象有 SetVirtualMachineData 写下的记录：ReadAcquire 读到 VmRecorded = 1 之后才读三个字段，
 *      与写方的 InterlockedExchange 配对（render.h RKG_PROCESS 段的发布规则）。
 * 工作者对象的内存由来宾对象的登记引用保活，工作者进程已销毁时记录照样可读（收下之后不变）。不取锁、不加引用。 */
BOOLEAN RkgProcessVmRecord(_In_opt_ PRKG_PROCESS Process, _Out_ GUID *Guid, _Out_ ULONG *Secure)
{
  PRKG_PROCESS W;
  uint32_t     Valid;
  uint32_t     Recorded;

  if (Process == NULL || Process->VmProcess == 0 || Process->VmWorker == NULL) {
    return FALSE;
  }
  W = Process->VmWorker;
  Valid = (W->VmWorkerProcess != 0) ? 1u : 0u;
  Recorded = (Valid != 0u && ReadAcquire(&W->VmRecorded) != 0) ? 1u : 0u;
  if (RkgPvVmResolve(1u, 1u, Valid, Recorded) != 0u) {
    return FALSE;
  }
  *Guid = W->VmGuid;
  *Secure = W->VmSecure;
  return TRUE;
}

/* 虚拟机数据（vm-data）：工作者进程读自己对象上的记录。RkgProcessVmRecord 只认带 VirtualMachineProcess 的来宾，
 * 工作者对象它判不出；SetVirtualMachineData 只在核过工作者标志之后才写 VmRecorded，所以这里只按同一发布规则读：
 * ReadAcquire 读到 VmRecorded = 1 之后才读 VmGuid 与 VmSecure（render.h RKG_PROCESS 段）。不取锁、不加引用。 */
BOOLEAN RkgProcessVmOwnRecord(_In_opt_ PRKG_PROCESS Process, _Out_ GUID *Guid, _Out_ ULONG *Secure)
{
  if (Process == NULL || ReadAcquire(&Process->VmRecorded) == 0) {
    return FALSE;
  }
  *Guid = Process->VmGuid;
  *Secure = Process->VmSecure;
  return TRUE;
}

/* render.h paging.c 段：肇事进程对象 → 归属快照（值拷贝，render.h 的 RKG_VM_ATTR）。
 * 填好之后到日志写出来之间，来宾与工作者进程都可能被销毁，所以只拷值、不存指针；GUID 与进程名的写法与
 * escape.c 的拒绝日志一致（没名字写 (none)，日志侧拼）。分类见 vmpolicy.h 的 RkgPvFaultAttr：
 *   宿主进程（VmProcess = 0）→ Attr = 0，调用方不加后缀（三处的行与加入归属之前逐字相同）；
 *   虚拟机进程判不出记录（没登记到工作者进程对象，或 SetVirtualMachineData 没来过）→ Attr = 1，日志写 vm unknown；
 *   判出 → Attr = 2，拷 GUID 与来宾进程名；Worker 回工作者进程对象，调用方只在本次调用内给它自增
 *   RKG_PROCESS.VmFaults / VmTimeouts（每虚拟机两个计数，只进日志，不进 RKG_DIAG）。
 * 只读内存、不拿锁。调用处在 KMUTEX 锁内（AsLock / SchedLock，PASSIVE_LEVEL）或调度线程锁外。 */
VOID RkgProcessVmAttr(_In_opt_ PRKG_PROCESS Process, _Out_ RKG_VM_ATTR *Attr, _Out_opt_ PRKG_PROCESS *Worker)
{
  GUID  G;
  ULONG Secure;

  if (Worker != NULL) {
    *Worker = NULL;
  }
  RtlZeroMemory(Attr, sizeof(*Attr));
  if (Process == NULL || Process->VmProcess == 0) {
    return;                                          // 宿主进程（含工作者进程自己）：Attr = 0
  }
  if (!RkgProcessVmRecord(Process, &G, &Secure)) {
    Attr->Attr = 1u;                                 // 虚拟机进程但判不出所属虚拟机：vm unknown
    return;
  }
  Attr->Attr = 2u;
  Attr->Guid = G;
  Attr->NameChars = Process->VmNameChars;
  RtlCopyMemory(Attr->Name, Process->VmName, sizeof(WCHAR) * RKG_PV_NAME_CHARS);
  Attr->Name[RKG_PV_NAME_CHARS] = L'\0';
  if (Worker != NULL) {
    *Worker = Process->VmWorker;                     // RkgProcessVmRecord 判出记录时非 NULL；由 Process 的登记引用保活
  }
}

/* 归属快照 → 日志行的归属后缀（render.h 的声明写了用法）。文字由 vmpolicy.h 的纯函数 RkgPvAttrText 生成，
 * 五处日志行各只有一条 GpuLog，后缀以 %s 拼在固定位置；宿主进程（Attr = 0）得到空串，行与不加归属时逐字相同。
 * 计数取 Attr->Count。缓冲不够时得到空串（调用方给 RKG_PV_ATTR_TEXT_MAX 字节就够）。任意 IRQL：不调格式化库。 */
PCSTR RkgProcessVmAttrFormat(_In_ const RKG_VM_ATTR *Attr, _In_opt_ PCSTR CountWord, _Out_writes_z_(Cb) PCHAR Buf, _In_ ULONG Cb)
{
  (VOID)RkgPvAttrText(Buf, Cb, Attr->Attr, (const uint8_t *)&Attr->Guid, (const uint16_t *)Attr->Name, Attr->NameChars,
                      CountWord, Attr->Count);
  return Buf;
}

/* 进程对象里的进程名 → 日志的 %wZ（建进程、建设备、建上下文与 Escape 拒绝几处共用这一个）。系统没给名字
 * （VmNameChars = 0）或没有进程对象时指向 "(none)"，不写空的引号。UNICODE_STRING 指进进程对象本身，只在调用方
 * 持有该进程（所在 DDI 期间）时有效；Length 不含结尾 NUL（见 vmpolicy.h 的 RkgPvNameCharsFrom）。 */
VOID RkgProcessVmName(_In_opt_ PRKG_PROCESS P, _Out_ PUNICODE_STRING Name)
{
  static WCHAR kNoName[] = L"(none)";

  if (P != NULL && P->VmNameChars != 0ul) {
    Name->Buffer = P->VmName;
    Name->Length = (USHORT)(P->VmNameChars * sizeof(WCHAR));
  } else {
    Name->Buffer = kNoName;
    Name->Length = (USHORT)(sizeof(kNoName) - sizeof(WCHAR));
  }
  Name->MaximumLength = Name->Length;
}

/* 按 GPU VA 查一个进程的页表（只读查询，给 Escape 的走表用；render.h 声明了"paging.c 段"）。只读快照：RootPa/RootNumEntries
 * 是 AsLock 下写的 64/32 位对齐量（读到的是某一次 SetRootPageTable 的值）；叶表 PA 在 CreateProcess 后只读；叶描述符经 WC
 * 映射 volatile 读。SetRootPageTable 没来过（RootPa == 0）时用根级 UPDATE 观察到的根表 PA 最后处理并置 RKG_PTQ_F_ROOT_OBSERVED；
 * AsId/AsActiveCnt 是该 VM 的 AS 无锁快照。 */
_IRQL_requires_(PASSIVE_LEVEL)
NTSTATUS RkgProcessQueryPt(_In_opt_ HANDLE hKmdProcess, _In_ ULONG64 Va, _Out_ RKG_PT_QUERY *Out)
{
  PRKG_PROCESS P = RkgPgProc(hKmdProcess);

  RtlZeroMemory(Out, sizeof(*Out));
  if (P == NULL) {
    return STATUS_INVALID_HANDLE;
  }
  Out->AsId = -1;
  Out->Flags = (P->Flags.SystemProcess ? RKG_PTQ_F_SYSTEM : 0) | (RkgProcessResvLinked(hKmdProcess) ? RKG_PTQ_F_LINKED : 0);
  if (P->Vm != NULL) {
    Out->RootPa = P->Vm->RootPa;
    Out->RootNumEntries = P->Vm->RootNumEntries;
    Out->AsId = P->Vm->AsId;                         // 无锁快照（未绑定硬件 AS 时为 -1）
    Out->AsActiveCnt = (ULONG)P->Vm->ActiveCnt;
    if (Out->RootPa != 0 && !P->Vm->RootFromDdi) {
      Out->Flags |= RKG_PTQ_F_ROOT_OBSERVED;         // Vm->RootPa 来自执行时观察到的 lvl-3 UPDATE（不是 SetRootPageTable）
    }
  }
  if (Out->RootPa == 0 && P->RootPaSeen != 0) {
    Out->RootPa = P->RootPaSeen;                     // 根级 UPDATE 观察值最后处理
    Out->Flags |= RKG_PTQ_F_ROOT_OBSERVED;
  }
  Out->ResvStart = P->ResvStart;
  Out->ResvSize = P->ResvSize;
  Out->LeafCount = P->LeafCount;
  Out->LinkedMask = (ULONG)P->LinkedMask[0];         // 只给前 32 张（0xE02 的 linked_mask 是 32 位，ABI 不变）；全部看 F_LINKED
  if (P->LeafCount == RKG_RESV_LEAVES && Va >= P->ResvStart && Va - P->ResvStart < P->ResvSize) {
    ULONG64 Off = Va - P->ResvStart;
    ULONG   Slot = (ULONG)(Off / RKG_RESV_LEAF_SPAN);

    Out->Flags |= RKG_PTQ_F_IN_RESV;
    Out->LeafPa = P->LeafPa[Slot];
    Out->LeafPte = P->LeafCpu[Slot][(Off % RKG_RESV_LEAF_SPAN) >> PAGE_SHIFT];
  }
  return STATUS_SUCCESS;
}

// =====================================================================================================================
// 5. DDI 入口
// =====================================================================================================================

/* d3dkmddi.h（PASSIVE）
 * 建 RKG_PROCESS（含 paging.c 的私有进程对象）与本进程 VM（AS 簿记，系统进程也建——SetRootPageTable 要记它的根表）；
 * 非系统进程调 DxgkCbReserveGpuVirtualAddressRange 预留 RKG_RESV_SIZE（256 MiB；2 MiB 对齐、AllowUserModeMapping = 0、
 * BaseAddress = 0 由 VidMm 选；开发板实测起点 0x200000），预留成功后一次分好 RKG_RESV_LEAVES 张（128）自管叶表并清零。
 * 预留或叶表失败都不致命：记日志 + 计数、进程照建（无叶表 = 不可建内核对象）。只在内存不足（进程对象或 VM 建不出）时
 * 返返回 STATUS_NO_MEMORY。
 * 另把 pArgs 的 VirtualMachineProcess / VirtualMachineWorkerProcess / hKmdVmWorkerProcess 与进程名（最多 64 个字符）
 * 记进进程对象（后续 CreateDevice 的权限判定与 Escape 限制要用）；标志非 0 时按标志组合记第一次一行，之后只计数。 */
NTSTATUS APIENTRY RkgDxgkCreateProcess(IN_CONST_HANDLE hAdapter, INOUT_PDXGKARG_CREATEPROCESS pArgs)
{
  PGPU_DEVICE                              Dev = (PGPU_DEVICE)hAdapter;
  RKG_PROCESS_X                           *X;
  PRKG_PROCESS                             P;
  DXGKARGCB_RESERVEGPUVIRTUALADDRESSRANGE  R;
  NTSTATUS                                 St;
  KIRQL                                    Irql;

  if (Dev == NULL || pArgs == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  RkgDiagCountDdi(Dev, RKG_DDI_CREATEPROCESS);
  X = (RKG_PROCESS_X *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*X), RKG_POOL_TAG);   // 已清零
  if (X == NULL) {
    GpuLog('E', "pg create_process: no memory");
    return STATUS_NO_MEMORY;
  }
  P = &X->P;
  P->Magic = RKG_PROCESS_MAGIC;
  P->Flags = pArgs->Flags;
  P->Dev = Dev;
  P->hDxgkProcess = pArgs->hDxgkProcess;
  P->Pid = PsGetCurrentProcessId();
  // 半虚拟化的进程标志、工作者进程与进程名原样记进进程对象。系统只在驱动声明了半虚拟化之后才带这些字段；
  // pProcessName 可以为 NULL，ProcessNameLength 是字符数（开发板实测含结尾 NUL），最多记 RKG_PV_NAME_CHARS 个（vmpolicy.h 的
  // RkgPvNameCharsFrom：去掉结尾 NUL，名字正好 64 个字符时仍记 64）。
  P->VmProcess = (ULONG)pArgs->Flags.VirtualMachineProcess;
  P->VmWorkerProcess = (ULONG)pArgs->Flags.VirtualMachineWorkerProcess;
  P->VmNameChars = RkgPvNameCharsFrom((pArgs->pProcessName != NULL) ? 1u : 0u, (ULONG)pArgs->ProcessNameLength,
                                      (const uint16_t *)pArgs->pProcessName);
  if (P->VmNameChars != 0) {
    RtlCopyMemory(P->VmName, pArgs->pProcessName, (SIZE_T)P->VmNameChars * sizeof(WCHAR));
  }
  P->VmName[P->VmNameChars] = L'\0';                  // 强制 NUL 收尾（对象是清零分配的，这里再写一次，"缺少"与"空串"分开）
  P->ResvStatus = STATUS_NOT_SUPPORTED;
  RkgLockInit(&P->ProcessLock);
  InitializeListHead(&P->VmGuestList);                 // 登记链（工作者进程用）；来宾侧的 VmWorkerLink
  InitializeListHead(&P->VmWorkerLink);                //   也初始化成空链，未登记时的链操作不会涉及零值链
  P->Ref = 1;                                          // VM 持有进程对象的一个引用（RkgVmRelease 放）
  St = RkgVmCreateForProcess(RkgEng(Dev), P, &P->Vm);
  if (!NT_SUCCESS(St)) {
    GpuLog('E', "pg create_process: VM bookkeeping allocation failed 0x%08x", St);
    ExFreePoolWithTag(X, RKG_POOL_TAG);
    return STATUS_NO_MEMORY;
  }
  // 来宾进程登记到工作者进程对象（VmGuestList + 一个引用 + VmWorker；摘链在 DestroyProcess 的 RkgPvVmGuestTeardown，
  // 引用在本对象最终释放时放）。放在 VM 簿记建成之后：从这里起 CreateProcess 没有会失败的路径，不需要回滚。
  if (P->VmProcess != 0) {
    RkgProcessVmWorkerRegister(P, pArgs->hKmdVmWorkerProcess);
  }

  // 预留只能在 CreateProcess 内做；只给用户进程预留（系统进程没有 CSF 内核对象）
  if (!pArgs->Flags.SystemProcess) {
    if (Dev->Iface.DxgkCbReserveGpuVirtualAddressRange == NULL || Dev->Iface.DeviceHandle == NULL) {
      P->ResvStatus = STATUS_DEVICE_NOT_READY;       // StartDevice 还没存回调表（不该发生）
    } else {
      RtlZeroMemory(&R, sizeof(R));
      R.hDxgkProcess = pArgs->hDxgkProcess;
      R.SizeInBytes = RKG_RESV_SIZE;
      R.Alignment = RKG_RESV_ALIGN;
      R.BaseAddress = 0;
      R.AllowUserModeMapping = 0;
      P->ResvStatus = Dev->Iface.DxgkCbReserveGpuVirtualAddressRange(Dev->Iface.DeviceHandle, &R);
      if (NT_SUCCESS(P->ResvStatus)) {
        P->ResvStart = R.StartVirtualAddress;
        P->ResvSize = RKG_RESV_SIZE;
      }
    }
    RkgDiagCountPg(Dev, NT_SUCCESS(P->ResvStatus) ? RKG_PGC_RESV_OK : RKG_PGC_RESV_FAIL);
    if (NT_SUCCESS(P->ResvStatus)) {
      if ((P->ResvStart & (RKG_RESV_LEAF_SPAN - 1)) != 0) {
        // 粒度：起点必须按叶表覆盖对齐，否则一张自管叶表会和 VidMm 的表共用一项（文档："can't be shared"）——不建叶表
        RkgDiagCountPg(Dev, RKG_PGC_LEAF_FAIL);
        GpuLog('E', "pg create_process %p: reservation start %llx is not 2 MiB aligned; no KMD leaf tables", P, P->ResvStart);
      } else {
        RkgPgLeavesAlloc(Dev, X);
      }
    }
  }
  // 活进程表：对象建好之后挂上（此后没有失败路径），分页执行按它认 hProcess（RkgPgProcLive）；DestroyProcess 摘
  KeAcquireSpinLock(&Dev->DevListLock, &Irql);
  InsertTailList(&Dev->ProcList, &P->DevProcLink);
  KeReleaseSpinLock(&Dev->DevListLock, Irql);
  pArgs->hKmdProcess = (HANDLE)P;
  RkgDiagCountPg(Dev, RKG_PGC_PROCESS_CREATED);
  GpuLog(NT_SUCCESS(P->ResvStatus) || pArgs->Flags.SystemProcess ? 'I' : 'W',
         "pg create_process %p: dxgk %p flags %x pid %p vm %u; KMD leaf-table reserve %s 0x%08x [%llx, %llx), %u KMD leaf tables, "
         "KMD level-1 table pa %llx", P,
         pArgs->hDxgkProcess, pArgs->Flags.Value, P->Pid, P->Vm->Id,
         pArgs->Flags.SystemProcess ? "skipped (system process)" : "status", P->ResvStatus, P->ResvStart, P->ResvStart + P->ResvSize,
         P->LeafCount, P->KmdL1Pa);
  // 虚拟机进程的观测。同一个标志组合只记第一次，之后只计数（同一个原因只写第一次）。
  // 分类见 vmpolicy.h 的 RkgPvProcessClass：1 = 只有 VirtualMachineProcess，2 = 只有 VirtualMachineWorkerProcess，
  // 3 = 两个都有。进程名已经截到 RKG_PV_NAME_CHARS 个字符、在 P->VmName 里 NUL 收尾。
  if (RkgPvProcessClass(P->VmProcess, P->VmWorkerProcess) != 0 && RkgEng(Dev) != NULL) {
    RKG_PV_OBS    *O = &RkgEng(Dev)->Pv;
    UNICODE_STRING N;
    ULONG          Class = RkgPvProcessClass(P->VmProcess, P->VmWorkerProcess);
    ULONG          Old;
    LONG           Nth;

    Old = (ULONG)InterlockedOr(&O->ProcSeen, (LONG)RkgPvSeenBit(Class));
    Nth = InterlockedIncrement(&O->ProcCount[Class]);
    RkgProcessVmName(P, &N);
    if (RkgPvFirstLog((int32_t)Old, Class)) {
      GpuLog('I', "pg create_process %p: virtual machine process #%ld flags 0x%x (VirtualMachineProcess %u, "
             "VirtualMachineWorkerProcess %u), vm worker process %p, name %wZ (%u of %u chars recorded); later processes "
             "of this kind are only counted", P, Nth, pArgs->Flags.Value, P->VmProcess, P->VmWorkerProcess,
             pArgs->hKmdVmWorkerProcess, &N, P->VmNameChars, pArgs->ProcessNameLength);
    }
  }
  return STATUS_SUCCESS;
}

/* d3dkmddi.h（PASSIVE）
 * 摘下进程（magic 失效、在 PagingLock 内摘出活进程表——之后执行的排队记录查不到本进程，一项不写地作废，见第 2 节节首；
 * 链接位清零）→ vm.c 的
 * RkgVmProcessDestroy：释放 VM 的 AS（若占）→ heap 池 → 报告残留内核对象 → 释放进程持有的 VM 引用；VM 最后一个引用 →
 * RkgProcessPut 释放 128 张叶表 → RKG_PROCESS（虚拟机工作者进程对象在释放时写清理汇总行）。
 * 残留内核对象（其上下文没先销毁）还持 VM 引用时，叶表与进程对象推迟到它们拆完（不在它们底下放页，见 render.h 的
 * RKG_PROCESS 段）。预留区本身随进程由 VidMm 回收。虚拟机进程在 VM 收尾之前先做退出清理（来宾：整组终止 + 从工作者对象
 * 摘链；工作者：终止仍登记的来宾的组），见下面的函数内注释。 */
NTSTATUS APIENTRY RkgDxgkDestroyProcess(IN_CONST_HANDLE hAdapter, IN_CONST_HANDLE hKmdProcess)
{
  PGPU_DEVICE  Dev = (PGPU_DEVICE)hAdapter;
  PRKG_PROCESS P = RkgPgProc(hKmdProcess);

  if (Dev != NULL) {
    RkgDiagCountDdi(Dev, RKG_DDI_DESTROYPROCESS);
  }
  if (P == NULL) {
    GpuLog('W', "pg destroy_process: unknown handle %p", hKmdProcess);
    return STATUS_SUCCESS;
  }
  GpuLog('I', "pg destroy_process %p (dxgk %p, pid %p, vm %u, reservation [%llx, %llx), %u KMD leaf tables, linked %u)", P,
         P->hDxgkProcess, P->Pid, P->Vm->Id, P->ResvStart, P->ResvStart + P->ResvSize, P->LeafCount, RkgPgLinkedCount(P));
  RkgDiagCountPg(P->Dev, RKG_PGC_PROCESS_DESTROYED);
  P->Magic = RKG_PROCESS_MAGIC_DEAD;
  // 虚拟机退出清理（先于 VM 收尾——之后 P 可能随最后一个引用释放，组终止的计数要落在工作者进程对象上，汇总行在
  // 工作者对象释放时写）。来宾进程：终止本进程的全部组并从工作者进程对象摘链。工作者进程：终止仍登记、还没进入
  // 自己销毁的来宾的组；来宾的指针与登记引用不动（生存期规则见 vmpolicy.h 的 RkgPvVmLifeAction）。宿主进程不走
  // 这里（RkgPvProcessClass = 0）。
  if (RkgPvProcessClass(P->VmProcess, P->VmWorkerProcess) != 0) {
    if (P->VmWorkerProcess != 0) {
      RkgPvVmWorkerCleanup(P);
    }
    if (P->VmProcess != 0) {
      RkgPvVmGuestTeardown(P);
    }
  }
  RkgPgLinkSet(P, 0, RKG_RESV_LEAVES - 1, FALSE);     // 链接位全清
  // VID-MMU-SHAD：归还影子页表。持 PagingLock 与两条分页执行路径串行化——已经进了钩子的记录先执行完，之后不会再有
  //   记录往已还给表页缓存的页里写（那张页可能已分给别的进程的自管叶表）。
  //   锁序 PagingLock → HwGate → AsLock，本处只取最外层；RkgPgEvictHook 在 PagingLock 之下杀组不反过来等这里。
  // 归还之前先把本进程的作业从视频队列里清掉。作业里存着影子目录的物理地址，目录
  //   归还表页缓存之后那张页可能已分给别的进程的自管叶表，单元按 DTE_ADDR 访存就写到别人的页表上。清队列在
  //   PagingLock 之内、RkgVidShadRelease 之前，与两条分页执行路径串行；它自己只取 VidJobLock，不反序取本锁。
  //   上下文是否都销毁了不作为前提：这里按本进程 VM 的 RKG_VM.Seq 清（全设备单调、不复用），不看上下文，也不按进程号——
  //   虚拟机的全部进程在宿主上共用 vmmem 的进程号，按进程号清会把同一台虚拟机里别的来宾的作业一并清掉。
  if (P->Dev != NULL) {
    KIRQL Irql;

    RkgLockAcquire(&P->Dev->PagingLock);
    // 摘出活进程表（PagingLock 之内）：正在执行的记录持着 PagingLock，查到的进程活到它执行完；此后执行的记录查不到本进程，
    //   按"进程已销毁"作废，不再解引用这个可能随后就释放的对象（RkgPgProcLive）。
    KeAcquireSpinLock(&P->Dev->DevListLock, &Irql);
    RemoveEntryList(&P->DevProcLink);
    InitializeListHead(&P->DevProcLink);
    KeReleaseSpinLock(&P->Dev->DevListLock, Irql);
    // 先清这个进程的作业。清掉的若是某个引擎正在执行的队首，单元可能还在按那一份影子访存，清队列按引擎登记扣留；
    //   复位路径清掉本进程队首的那一次也在摘下队首的同一段锁里登记，因此这里清完队列之后链上的扣留是全的。
    //   RkgVidShadRelease 对两份影子各自判断：被用它访存的引擎扣留的（看 vdec0 与编码核 0，VSI 看 AV1）交给
    //   全部这样的扣留项（不还页，这些引擎都复位或下电关闭分页之后由最后一个还），没被扣留的仍然还。系统不保证
    //   DestroyProcess 到达时节点已经空闲（docs\external\dxgkrnl\other.md 的"进程、上下文与销毁"一节）
    RkgVidJobPurge(P->Dev, P->Vm->Seq, FALSE, "process destroyed");
    RkgVidShadRelease(P);
    RkgLockRelease(&P->Dev->PagingLock);
  }
  RkgVmProcessDestroy(P->Vm);                        // 之后不再访问 P（可能已释放）
  return STATUS_SUCCESS;
}

/* d3dkmddi.h（VOID 返回，无成败可报）
 * hContext → RKG_CONTEXT（核 magic）→ 所属 RKG_DEVICE（核 magic）→ hKmdProcess → RKG_PROCESS → VM：记 RootPa =
 * Address.SegmentOffset、RootNumEntries；该 VM 已占 AS → vm.c 的 RkgVmSetRoot 在 HwGate 共享 + AsLock 下 RkgAsEnable
 * （TRANSTAB + UPDATE）。
 * Address.SegmentId 应为系统内存口径（页表段 = 0）：不是 0、地址不对齐或越过 40 位时照记并打 'W'
 * 【推断：SegmentId 为 0 时 SegmentOffset = 物理地址】。 */
VOID APIENTRY RkgDxgkSetRootPageTable(IN_CONST_HANDLE hAdapter, IN_CONST_PDXGKARG_SETROOTPAGETABLE pSetPageTable)
{
  PGPU_DEVICE  Dev = (PGPU_DEVICE)hAdapter;
  PRKG_CONTEXT C;
  PRKG_DEVICE  D = NULL;
  PRKG_PROCESS P = NULL;
  ULONG64      Root;
  BOOLEAN      AsUpdated = FALSE;

  if (Dev != NULL) {
    RkgDiagCountDdi(Dev, RKG_DDI_SETROOTPAGETABLE);
    RkgDiagCountPg(Dev, RKG_PGC_SET_ROOT);
  }
  if (pSetPageTable == NULL) {
    return;
  }
  Root = pSetPageTable->Address.SegmentOffset;
  C = RkgPgCtx(pSetPageTable->hContext);
  if (C != NULL && C->Device != NULL && C->Device->Magic == RKG_DEVICE_MAGIC) {
    D = C->Device;
    P = RkgPgProc(D->hKmdProcess);
  }
  if (P == NULL || P->Vm == NULL) {
    GpuLog('W', "pg set_root: ctx %p -> device %p -> process %p not found (root seg %u off %llx entries %u not recorded)",
           pSetPageTable->hContext, D, (D != NULL) ? D->hKmdProcess : NULL, pSetPageTable->Address.SegmentId, Root,
           pSetPageTable->NumEntries);
    return;
  }
  RkgVmSetRoot(P->Vm, Root, pSetPageTable->NumEntries, TRUE, &AsUpdated);   // DDI 来源优先于执行时的观察值
  if (P->RootPaSeen != 0 && P->RootPaSeen != Root) {
    GpuLog('W', "pg set_root: process %p: SetRootPageTable root %llx differs from the lvl-3 UPDATE root %llx (DDI value wins)", P, Root,
           P->RootPaSeen);
  }
  if (AsUpdated && Dev != NULL) {
    RkgDiagCountPg(Dev, RKG_PGC_ROOT_AS_UPDATE);
  }
  GpuLog((pSetPageTable->Address.SegmentId != 0 || (Root & 0xFFFull) != 0 || Root >= MCUPT_OA_LIMIT) ? 'W' : 'I',
         "pg set_root: ctx %p (%s) process %p vm %u: root seg %u off %llx entries %u recorded%s", pSetPageTable->hContext,
         C->System ? "system" : "normal", P, P->Vm->Id, pSetPageTable->Address.SegmentId, Root, pSetPageTable->NumEntries,
         AsUpdated ? ", AS updated" : " (no AS bound)");
}

/* d3dkmddi.h（SIZE_T 返回）
 * 4 级根表恰好 4 KiB/512 项，VidMm 一般不调用；NumberOfPte 不变（In/Out 原样），返返回 NumberOfPte × 8
 * （每项 8 字节 LPAE 描述符）。 */
SIZE_T APIENTRY RkgDxgkGetRootPageTableSize(IN_CONST_HANDLE hAdapter, INOUT_PDXGKARG_GETROOTPAGETABLESIZE pArgs)
{
  PGPU_DEVICE Dev = (PGPU_DEVICE)hAdapter;

  if (Dev != NULL) {
    RkgDiagCountDdi(Dev, RKG_DDI_GETROOTPAGETABLESIZE);
  }
  if (pArgs == NULL) {
    return (SIZE_T)0;
  }
  return (SIZE_T)pArgs->NumberOfPte * 8;
}

// 分页事件的三个数字字段只取本操作有效的成员，其余留 0。段取目标段（搬进哪一段），
// 字节数是这一操作搬的字节数或页表项折合的字节数，fence 只有 SIGNAL_MONITORED_FENCE 有值。
static VOID
RkgPgEtwFields (_In_ const DXGKARG_BUILDPAGINGBUFFER *A, _Out_ PULONG Segment, _Out_ PULONG64 Bytes, _Out_ PULONG64 Fence)
{
  ULONG i;

  *Segment = 0;
  *Bytes = 0;
  *Fence = 0;
  switch (A->Operation) {
  case DXGK_OPERATION_TRANSFER:
    *Segment = A->Transfer.Destination.SegmentId;
    *Bytes = A->Transfer.TransferSize;
    break;
  case DXGK_OPERATION_FILL:
    *Segment = A->Fill.Destination.SegmentId;
    *Bytes = A->Fill.FillSize;
    break;
  case DXGK_OPERATION_UPDATE_PAGE_TABLE:
    *Bytes = (ULONG64)A->UpdatePageTable.NumPageTableEntries * 8u;
    break;
  case DXGK_OPERATION_COPY_PAGE_TABLE_ENTRIES:
    for (i = 0; i < A->CopyPageTableEntries.NumRanges; i++) {
      *Bytes += (ULONG64)A->CopyPageTableEntries.pRanges[i].NumPageTableEntries * 8u;
    }
    break;
  case DXGK_OPERATION_FLUSH_TLB:
    if (A->FlushTlb.EndVirtualAddress > A->FlushTlb.StartVirtualAddress) {
      *Bytes = A->FlushTlb.EndVirtualAddress - A->FlushTlb.StartVirtualAddress;
    }
    break;
  case DXGK_OPERATION_NOTIFY_RESIDENCY:
    *Segment = A->NotifyResidency.PhysicalAddress.SegmentId;
    break;
  case DXGK_OPERATION_VIRTUAL_FILL:
    *Bytes = A->FillVirtual.FillSizeInBytes;
    break;
  case DXGK_OPERATION_VIRTUAL_TRANSFER:
    *Bytes = A->TransferVirtual.TransferSizeInBytes;
    break;
  case DXGK_OPERATION_SIGNAL_MONITORED_FENCE:
    *Fence = A->SignalMonitoredFence.MonitoredFenceValue;
    break;
  default:
    break;
  }
}

/* 未知分页操作的日志带操作名。编号 0～22 见 d3dkmddi.h 的 DXGK_OPERATION_*；17 起的名字在低级别头文件里不可见，
 * 所以这张表按号写字符串、不引用 DXGK_OPERATION_*。越界返回 "?"。 */
static PCSTR
RkgPgOpName (ULONG Op)
{
  static const char *const Names[] = {
    "TRANSFER", "FILL", "DISCARD_CONTENT", "READ_PHYSICAL", "WRITE_PHYSICAL", "MAP_APERTURE_SEGMENT",
    "UNMAP_APERTURE_SEGMENT", "SPECIAL_LOCK_TRANSFER", "VIRTUAL_TRANSFER", "VIRTUAL_FILL", "INIT_CONTEXT_RESOURCE",
    "UPDATE_PAGE_TABLE", "FLUSH_TLB", "UPDATE_CONTEXT_ALLOCATION", "COPY_PAGE_TABLE_ENTRIES", "NOTIFY_RESIDENCY",
    "SIGNAL_MONITORED_FENCE", "MAP_APERTURE_SEGMENT2", "NOTIFY_FENCE_RESIDENCY", "MAP_MMU", "UNMAP_MMU",
    "NOTIFY_RESIDENCY2", "NOTIFY_ALLOC",
  };

  return (Op < (ULONG)(sizeof(Names) / sizeof(Names[0]))) ? Names[Op] : "?";
}

/* 光圈段的 MAP/UNMAP 应答。段 1 是光圈段：上屏时 VidMm 把这一段后面的页交来（MDL 与 MdlOffset），换下时给哑页。
 * 页表建好时驱动把页写成 VOP2 的页表项，换下时改指 VidMm 给的哑页；不看就绪位（显示引擎复位期间就绪为 0 而表还在，
 * 这段时间的 MAP/UNMAP 也要进表）。写表与清 TLB 在 vopmmu.c，本函数只按 DDI 字段填请求并写日志。
 * 分页 DDI 只接受 STATUS_SUCCESS 与 STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER（本路径不写 DMA 缓冲），别的失败码系统按
 * 致命错误处理，所以拒绝也返返回 SUCCESS；VidMm 随后认为这一段已经映射（或已经撤下），而表项没有变。这是驱动与 VidMm
 * 记录不一致的错误，第一次写 'E'：对象、字段与取值，之后只计数（n=）。成功前 8 次 'I'，之后 'D'。 */
static PCSTR
RkgPgApReasonName (_In_ uint32_t St)
{
  switch (St) {
  case RKG_VOPMMU_AP_SEG:      return "segment id is not 1";
  case RKG_VOPMMU_AP_RANGE:    return "page count is 0 or offset + pages exceeds the aperture";
  case RKG_VOPMMU_AP_MDL:      return "MDL missing, or MDL offset + pages exceeds the MDL page count";
  case RKG_VOPMMU_AP_DUMMY:    return "dummy page is 0 or not page aligned";
  case RKG_VOPMMU_AP_NOTREADY: return "vop_mmu page table not built";
  default:                     return "unknown";
  }
}

static VOID
RkgPgBuildAperture (_In_ PGPU_DEVICE Dev, _Inout_ DXGKARG_BUILDPAGINGBUFFER *A, _In_ LONG N, _In_ BOOLEAN IsMap)
{
  RKG_VOPMMU_APREQ Req;
  PMDL             Mdl = NULL;
  PVOID            Alloc = NULL;
  uint64_t         Iova = 0;
  uint32_t         Zapped = 0u;
  uint32_t         St;
  uint32_t         Slot;
  LONG             Nth;
  static LONG      Seen[RKG_VOPMMU_AP_NOTREADY + 1u];   // 每种原因第一次写全（下标 = 结果码）

  RtlZeroMemory(&Req, sizeof(Req));
  Req.Map = IsMap ? 1u : 0u;
  if (IsMap) {
    Req.SegmentId = A->MapApertureSegment.SegmentId;
    Req.OffsetInPages = A->MapApertureSegment.OffsetInPages;
    Req.NumberOfPages = A->MapApertureSegment.NumberOfPages;
    Mdl = A->MapApertureSegment.pMdl;
    Alloc = A->MapApertureSegment.hAllocation;
    Req.HaveMdl = (Mdl != NULL) ? 1u : 0u;
    Req.MdlOffset = A->MapApertureSegment.MdlOffset;
    Req.MdlPages = (Mdl != NULL) ? ((uint64_t)MmGetMdlByteCount(Mdl) >> PAGE_SHIFT) : 0ull;
    Req.CacheCoherent = (uint32_t)A->MapApertureSegment.Flags.CacheCoherent;   // 只进日志：光圈的表项不分缓存属性
    Req.HaveAllocation = (Alloc != NULL) ? 1u : 0u;
    St = RkgVopMmuApertureMap(&Req, Mdl, &Iova, &Zapped);
  } else {
    Req.SegmentId = A->UnmapApertureSegment.SegmentId;
    Req.OffsetInPages = A->UnmapApertureSegment.OffsetInPages;
    Req.NumberOfPages = A->UnmapApertureSegment.NumberOfPages;
    Alloc = A->UnmapApertureSegment.hAllocation;
    Req.HaveAllocation = (Alloc != NULL) ? 1u : 0u;
    Req.DummyPa = (uint64_t)A->UnmapApertureSegment.DummyPage.QuadPart;
    St = RkgVopMmuApertureUnmap(&Req, &Iova, &Zapped);
  }
  if (St != RKG_VOPMMU_AP_OK) {
    Slot = (St <= RKG_VOPMMU_AP_NOTREADY) ? St : RKG_VOPMMU_AP_NOTREADY;
    Nth = InterlockedIncrement(&Seen[Slot]);
    GpuLog((Nth == 1) ? 'E' : 'D',
           "pg %s_aperture #%ld rejected (%s): seg %u off 0x%llx pages %llu mdl %p mdloff %u mdln %llu alloc %p cc %u "
           "dummy 0x%llx ready %u table %u; returned STATUS_SUCCESS (the paging DDI has no failure code for this), so "
           "VidMm counts the range as %s while the vop_mmu entries are unchanged (n=%ld)", IsMap ? "map" : "unmap", N,
           RkgPgApReasonName(St), Req.SegmentId, (ULONG64)Req.OffsetInPages, (ULONG64)Req.NumberOfPages, Mdl,
           Req.MdlOffset, (ULONG64)Req.MdlPages, Alloc, Req.CacheCoherent, (ULONG64)Req.DummyPa, RkgVopMmuReady(),
           (RkgVopMmuTableDirPa() != 0) ? 1u : 0u, IsMap ? "mapped" : "unmapped", Nth);
    return;
  }
  if (IsMap) {
    GpuLog((N <= 8) ? 'I' : 'D',
           "pg map_aperture #%ld: seg %u off 0x%llx pages %llu mdl %p mdloff %u alloc %p cc %u -> iova 0x%llx ready %u%s",
           N, Req.SegmentId, (ULONG64)Req.OffsetInPages, (ULONG64)Req.NumberOfPages, Mdl, Req.MdlOffset, Alloc,
           Req.CacheCoherent, (ULONG64)Iova, RkgVopMmuReady(),
           (Zapped != 0u) ? " (both groups TLB cleared)" : " (TLB clear deferred: done when paging opens)");
  } else {
    RkgDispUnmapScanCheck(Dev, Iova, Req.NumberOfPages, Alloc, (int32_t)N);
    GpuLog((N <= 8) ? 'I' : 'D',
           "pg unmap_aperture #%ld: seg %u off 0x%llx pages %llu alloc %p dummy 0x%llx -> iova 0x%llx ready %u%s", N,
           Req.SegmentId, (ULONG64)Req.OffsetInPages, (ULONG64)Req.NumberOfPages, Alloc, (ULONG64)Req.DummyPa,
           (ULONG64)Iova, RkgVopMmuReady(),
           (Zapped != 0u) ? " (both groups TLB cleared)" : " (TLB clear deferred: done when paging opens)");
  }
}

/* d3dkmddi.h（PASSIVE）
 * UPDATE_PAGE_TABLE / COPY_PAGE_TABLE_ENTRIES / FLUSH_TLB 生成记录或当场执行；NOTIFY_RESIDENCY 记驻留簿记（生成时做，
 * 无硬件动作、不进记录）；其余操作（INIT_CONTEXT_RESOURCE、UPDATE_CONTEXT_ALLOCATION、VIRTUAL_FILL、VIRTUAL_TRANSFER……）
 * 记日志 + 计数、按空操作返返回 SUCCESS：不返返回 NOT_SUPPORTED（其它失败码会被当致命错误），也不静默。
 * MAP/UNMAP_APERTURE_SEGMENT（段 1 光圈段）逐页写 VOP2 的页表并清 TLB、换下改指 VidMm 给的哑页（vopmmu.c 的
 * RkgVopMmuApertureMap / Unmap）。只返返回 SUCCESS 或 INSUFFICIENT_DMA_BUFFER。 */
NTSTATUS APIENTRY RkgDxgkBuildPagingBuffer(IN_CONST_HANDLE hAdapter, IN_PDXGKARG_BUILDPAGINGBUFFER pBuildPagingBuffer)
{
  PGPU_DEVICE                 Dev = (PGPU_DEVICE)hAdapter;
  DXGKARG_BUILDPAGINGBUFFER  *A = pBuildPagingBuffer;
  ULONG                       Op;
  LONG                        N;
  ULONG                       Segment;
  ULONG64                     Bytes;
  ULONG64                     Fence;
  NTSTATUS                    St = STATUS_SUCCESS;

  if (Dev == NULL || A == NULL) {
    return STATUS_SUCCESS;                           // 不会发生；不给 dxgkrnl 致命失败码
  }
  RkgDiagCountDdi(Dev, RKG_DDI_BUILDPAGINGBUFFER);
  Op = (ULONG)A->Operation;
  N = RkgDiagCountPgOp(Dev, Op);
  RkgPgPtBufferEnter(Dev, A);                        // 换了一份分页缓冲：这一份里的记录属于新批次

  switch (A->Operation) {
  case DXGK_OPERATION_UPDATE_PAGE_TABLE:
    St = RkgPgBuildUpdate(Dev, A);
    break;
  case DXGK_OPERATION_COPY_PAGE_TABLE_ENTRIES:
    St = RkgPgBuildCopy(Dev, A);
    break;
  case DXGK_OPERATION_FLUSH_TLB:
    St = RkgPgBuildFlushTlb(Dev, A);
    break;
  case DXGK_OPERATION_NOTIFY_RESIDENCY:
    // 簿记 RKG_ALLOC.Resident = Resident，PhysicalAddress 只进日志（RkgAllocNoteResidency 自己记 'I'/'W' 与
    // Diag.AllocResident*）；无硬件动作（光圈段无 GART）。ExplicitResidencyNotification = 0 时是否还会来，未确认。
    (VOID)RkgAllocNoteResidency(Dev, A->NotifyResidency.hAllocation, (BOOLEAN)(A->NotifyResidency.Resident != 0),
                                A->NotifyResidency.PhysicalAddress.SegmentId, A->NotifyResidency.PhysicalAddress.SegmentOffset);
    GpuLog('D', "pg notify_residency #%ld: alloc %p resident %u seg %u off %llx%s", N, A->NotifyResidency.hAllocation,
           (ULONG)A->NotifyResidency.Resident, A->NotifyResidency.PhysicalAddress.SegmentId,
           A->NotifyResidency.PhysicalAddress.SegmentOffset, A->pDmaBuffer == NULL ? " (immediate)" : "");
    break;
  case DXGK_OPERATION_MAP_APERTURE_SEGMENT:
  case DXGK_OPERATION_UNMAP_APERTURE_SEGMENT:
    // 段 1 是光圈段，写 VOP2 的页表或改指哑页；拒绝时也返返回 SUCCESS（分页 DDI 只接受两个返回码）
    RkgPgBuildAperture(Dev, A, N, (A->Operation == DXGK_OPERATION_MAP_APERTURE_SEGMENT) ? TRUE : FALSE);
    break;
  default:
    // 不该来的操作：记日志、按空操作完成（前 4 次 'W' 留证据，之后 'D'）。MAP/UNMAP_APERTURE_SEGMENT2（op[17]）与
    // INIT_CONTEXT_RESOURCE/UPDATE_CONTEXT_ALLOCATION 在不用上下文分配时不该来。日志带操作名。
    GpuLog(N <= 4 ? 'W' : 'D', "pg operation %u (%s) #%ld: not expected (logged, treated as no-op)", Op,
           RkgPgOpName(Op), N);
    break;
  }
  RkgPgEtwFields(A, &Segment, &Bytes, &Fence);
  RkgEtwPagingOp(Op, Segment, Bytes, Fence, St);       // 高频：只写事件，不写日志
  RkgPgPtBufferLeave(Dev, A);                          // 记下交回时的私有数据游标（下一次接着这个位置就是同一份缓冲）
  return St;
}
