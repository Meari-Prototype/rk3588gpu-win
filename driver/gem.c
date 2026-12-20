// gem.c：内核 BO（后备页、WC 映射、引用计数、配额）、内核 BO 助手（建、拆与映射）、表页缓存。
// 文档：KMD-MEM-KBUF
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 来源：panthor_gem.c 的 panthor_kernel_bo_create、panthor_kernel_bo_destroy（建与拆的顺序；Linux drivers/gpu/drm/panthor，
//   SPDX GPL-2.0 or MIT，按 MIT 使用；Copyright 2019 Linaro, Ltd, Rob Herring <robh@kernel.org>、2023 Collabora ltd.、
//   2025 Amazon.com, Inc. or its affiliates、2025 ARM Limited）。MDL 后备页、WC 映射与表页缓存是 Windows 侧新写。
// 用户可见的 BO 句柄、mmap 与用户映射不在驱动里：用户态的显存一律是 WDDM 分配（alloc.c）。
//
// 锁：表页缓存自带快速互斥（叶子）。BO 引用计数是原子的；RkgBoPut 归零时在 PASSIVE 放页（MmFreePagesFromMdl 要求
// ≤ APC_LEVEL）。表页缓存也发每进程预留区的 KMD 叶表（paging.c 的 CreateProcess）；Vm != NULL 的内核 BO 由 vm.c 映射到
// 进程预留区。
#include "render.h"
#include "vamap.h"     // VA_ALLOC（Eng->McuWinAlloc 在设备删除时收）

#define RKG_BO_PA_HIGH       ((1ull << 40) - 1)   // 后备页 PA < 2^40（MMU_FEATURES PA 40 位）
#define RKG_TP_PA_4G         ((1ull << 32) - 1)   // 4 GiB 以下的块：块内页的物理地址都不超过它（VSI 的表页上限）
#define RKG_TP_CHUNK_PAGES   16u             // 表页缓存：一次向 Mm 申请 64 KiB

// ---- 私有对象 -------------------------------------------------------------------------------------------------------

// 表页缓存的一块（16 页、WC 内核映射）
typedef struct _RKG_TP_CHUNK {
  LIST_ENTRY      Link;
  PMDL            Mdl;
  PUCHAR          Cpu;           // 64 KiB 的内核 WC 映射
  ULONG           FreeMask;      // bit i = 第 i 页空闲
  ULONG64         High;          // 这一块向 Mm 申请时的物理地址上限：块内的页都在它之下；只发给上限不超过
                                 //   请求 Limit 的请求（4 GiB 以下的块只服务 4 GiB 以下的取页入口）
  ULONG64         Pa[RKG_TP_CHUNK_PAGES];
} RKG_TP_CHUNK;

// Eng->TablePages 指向它（第一次用时建，设备删除时 RkgGemEngineCleanup 收）
typedef struct _RKG_TP_CACHE {
  FAST_MUTEX      Lock;          // 叶子锁
  LIST_ENTRY      Chunks;
  ULONG           ChunkCount;
  ULONG           PagesInUse;
} RKG_TP_CACHE;

// ---- 表页缓存：页表页一次要 64 KiB（16 页，WC），按页发放；整块空闲就还给系统 ------------------------------

static RKG_TP_CACHE *
RkgTpCache (PRKG_ENGINE Eng)
{
  RKG_TP_CACHE *C = (RKG_TP_CACHE *)Eng->TablePages;
  RKG_TP_CACHE *New;

  if (C != NULL) {
    return C;
  }
  New = (RKG_TP_CACHE *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*New), RKG_POOL_TAG);
  if (New == NULL) {
    return NULL;
  }
  ExInitializeFastMutex(&New->Lock);
  InitializeListHead(&New->Chunks);
  C = (RKG_TP_CACHE *)InterlockedCompareExchangePointer(&Eng->TablePages, New, NULL);
  if (C != NULL) {
    ExFreePoolWithTag(New, RKG_POOL_TAG);          // 别的线程先建好了
    return C;
  }
  return New;
}

static VOID
RkgTpChunkFree (RKG_TP_CHUNK *K)
{
  MmUnmapLockedPages(K->Cpu, K->Mdl);
  MmFreePagesFromMdl(K->Mdl);
  ExFreePool(K->Mdl);
  ExFreePoolWithTag(K, RKG_POOL_TAG);
}

static RKG_TP_CHUNK *
RkgTpChunkAlloc (ULONG64 HighPa)
{
  PHYSICAL_ADDRESS Low;
  PHYSICAL_ADDRESS High;
  PHYSICAL_ADDRESS Skip;
  RKG_TP_CHUNK    *K;
  PPFN_NUMBER      Pfn;
  ULONG            i;

  K = (RKG_TP_CHUNK *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*K), RKG_POOL_TAG);
  if (K == NULL) {
    return NULL;
  }
  Low.QuadPart = 0;
  High.QuadPart = (LONGLONG)HighPa;
  Skip.QuadPart = 0;
  K->Mdl = MmAllocatePagesForMdlEx(Low, High, Skip, RKG_TP_CHUNK_PAGES * PAGE_SIZE, MmWriteCombined,
                                   MM_ALLOCATE_FULLY_REQUIRED);
  if (K->Mdl == NULL) {
    ExFreePoolWithTag(K, RKG_POOL_TAG);
    return NULL;
  }
  if (MmGetMdlByteCount(K->Mdl) != RKG_TP_CHUNK_PAGES * PAGE_SIZE) {
    MmFreePagesFromMdl(K->Mdl);
    ExFreePool(K->Mdl);
    ExFreePoolWithTag(K, RKG_POOL_TAG);
    return NULL;
  }
  K->Cpu = (PUCHAR)MmMapLockedPagesSpecifyCache(K->Mdl, KernelMode, MmWriteCombined, NULL, FALSE,
                                                NormalPagePriority | MdlMappingNoExecute);
  if (K->Cpu == NULL) {
    MmFreePagesFromMdl(K->Mdl);
    ExFreePool(K->Mdl);
    ExFreePoolWithTag(K, RKG_POOL_TAG);
    return NULL;
  }
  Pfn = MmGetMdlPfnArray(K->Mdl);
  for (i = 0; i < RKG_TP_CHUNK_PAGES; i++) {
    K->Pa[i] = (ULONG64)Pfn[i] << PAGE_SHIFT;
  }
  K->High = HighPa;
  K->FreeMask = (1u << RKG_TP_CHUNK_PAGES) - 1;
  return K;
}

// 取一个表页：从已有的块里找一块空闲页，块向 Mm 申请时的物理地址上限不超过 Limit 才合格（发出的页都在块
//   的上限之下）。Limit 取 RKG_BO_PA_HIGH 时任何块都合格（原有的入口）；取 RKG_TP_PA_4G 时只有 4 GiB 以下
//   的块合格——4 GiB 以下的块对普通请求同样合格，普通请求可以消费它们，但普通块永远不发给 4 GiB 以下的请求
static NTSTATUS
RkgTablePageAllocLimit (PRKG_ENGINE Eng, PVOID *Cpu, PULONG64 Pa, ULONG64 Limit)
{
  RKG_TP_CACHE *C = RkgTpCache(Eng);
  RKG_TP_CHUNK *K = NULL;
  RKG_TP_CHUNK *New = NULL;
  PLIST_ENTRY   E;
  ULONG         i = 0;

  *Cpu = NULL;
  *Pa = 0;
  if (C == NULL) {
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  for (;;) {
    ExAcquireFastMutex(&C->Lock);
    if (New != NULL) {
      InsertHeadList(&C->Chunks, &New->Link);
      C->ChunkCount++;
      New = NULL;
    }
    for (E = C->Chunks.Flink; E != &C->Chunks; E = E->Flink) {
      RKG_TP_CHUNK *T = CONTAINING_RECORD(E, RKG_TP_CHUNK, Link);
      if (T->FreeMask != 0 && T->High <= Limit) {
        K = T;
        break;
      }
    }
    if (K != NULL) {
      while ((K->FreeMask & (1u << i)) == 0) {
        i++;
      }
      K->FreeMask &= ~(1u << i);
      C->PagesInUse++;
      ExReleaseFastMutex(&C->Lock);
      break;
    }
    ExReleaseFastMutex(&C->Lock);
    New = RkgTpChunkAlloc(Limit);                    // 锁外向 Mm 要一块（上限就是 Limit），再回去插入
    if (New == NULL) {
      if (Limit < RKG_BO_PA_HIGH) {
        GpuLog('E', "gem: table page cache: MmAllocatePagesForMdlEx(64 KiB, WC, below 4 GiB) failed");
      } else {
        GpuLog('E', "gem: table page cache: MmAllocatePagesForMdlEx(64 KiB, WC) failed");
      }
      return STATUS_INSUFFICIENT_RESOURCES;
    }
  }
  // 交出去之前清零（表页契约：已清零；WC 页只用对齐的 4/8 字节 volatile 写）
  CsfNcZero((volatile CSF_U32 *)(K->Cpu + (SIZE_T)i * PAGE_SIZE), PAGE_SIZE);
  *Cpu = K->Cpu + (SIZE_T)i * PAGE_SIZE;
  *Pa = K->Pa[i];
  return STATUS_SUCCESS;
}

_Use_decl_annotations_
NTSTATUS
RkgTablePageAlloc (PRKG_ENGINE Eng, PVOID *Cpu, PULONG64 Pa)
{
  return RkgTablePageAllocLimit(Eng, Cpu, Pa, RKG_BO_PA_HIGH);
}

// 4 GiB 以下的取页入口（VSI 的表页——PTA 页、目录与页表页——都必须在 4 GiB 以下：目录项与 PTA 项只存
//   32 位物理地址；影子同步与节点 2 的页表页走同一入口）。页的契约与 RkgTablePageAlloc 相同：4 KiB、写合并
//   映射、交出前已清零。向 Mm 的请求带了 4 GiB 的物理地址上限，分配不到时写一行 E 并回
//   STATUS_INSUFFICIENT_RESOURCES，调用者据此不为 VSI 打开分页
NTSTATUS
RkgTablePageAllocBelow4G (PRKG_ENGINE Eng, PVOID *Cpu, PULONG64 Pa)
{
  return RkgTablePageAllocLimit(Eng, Cpu, Pa, RKG_TP_PA_4G);
}

_Use_decl_annotations_
VOID
RkgTablePageFree (PRKG_ENGINE Eng, PVOID Cpu, ULONG64 Pa)
{
  RKG_TP_CACHE *C = (RKG_TP_CACHE *)Eng->TablePages;
  RKG_TP_CHUNK *Empty = NULL;
  PLIST_ENTRY   E;

  if (C == NULL || Cpu == NULL) {
    return;
  }
  ExAcquireFastMutex(&C->Lock);
  for (E = C->Chunks.Flink; E != &C->Chunks; E = E->Flink) {
    RKG_TP_CHUNK *K = CONTAINING_RECORD(E, RKG_TP_CHUNK, Link);
    PUCHAR        P = (PUCHAR)Cpu;
    ULONG         i;

    if (P < K->Cpu || P >= K->Cpu + RKG_TP_CHUNK_PAGES * PAGE_SIZE) {
      continue;
    }
    i = (ULONG)((P - K->Cpu) / PAGE_SIZE);
    if (K->Pa[i] != Pa || (K->FreeMask & (1u << i)) != 0) {
      GpuLog('E', "gem: table page free mismatch cpu=%p pa=%016llx", Cpu, Pa);
      break;
    }
    K->FreeMask |= 1u << i;
    C->PagesInUse--;
    if (K->FreeMask == (1u << RKG_TP_CHUNK_PAGES) - 1) {
      RemoveEntryList(&K->Link);                     // 整块空闲：还给系统（锁外释放）
      C->ChunkCount--;
      Empty = K;
    }
    break;
  }
  if (E == &C->Chunks) {
    GpuLog('E', "gem: table page cpu=%p pa=%016llx is not from the cache", Cpu, Pa);
  }
  ExReleaseFastMutex(&C->Lock);
  if (Empty != NULL) {
    RkgTpChunkFree(Empty);
  }
}

// ---- BO -----------------------------------------------------------------------------------------------

// 后备页清零之后的 CPU 缓存维护（Parameters\KboInit 不为 0 时做，缺省做）。
// 参考：panthor 的后备页由 shmem 层经可缓存的映射清零，清零留下的脏缓存行没有写回内存；panthor 在把页映射给 GPU 时
//   调 dma_map_sgtable(…, DMA_BIDIRECTIONAL, 0)（非一致设备上即 CPU 缓存维护），内核缓冲经
//   panthor_kernel_bo_create → panthor_vm_map_bo_range → panthor_gem_get_dev_sgt 走到它，早于内核的写合并映射与任何写入
//   [参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_gem.c:309-342]
//   [参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_mmu.c:1371]。不做的后果，同文件注释原文
//   "there's a risk of data leak or late corruption caused by a dirty cacheline being evicted"
//   [参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_gem.c:93-108]：GPU 读到页的前一个使用者的内容，
//   或迟到的零行盖掉 CPU 经写合并映射、GPU 经自己的访问已经写下的数据。
// 本驱动：MmAllocatePagesForMdlEx 把页填零，清零经过哪种缓存属性的映射、之后是否清理 CPU 缓存，文档没有写明
//   （docs/external/cpu-gpu-coherency.md 第 3.4 节）；因此不依赖系统，自己做一次 KeFlushIoBuffers(Mdl, FALSE, TRUE)，
//   原文 "flushes the memory region described by an MDL from caches of all processors"
//   [参考: ext-src/ms-learn-dma-cache/nf-wdm-keflushiobuffers.md]。
// 与 panthor 的次序差别有一处：panthor 先做缓存维护、后建写合并的 CPU 映射；这里先建写合并的内核映射、后做缓存维护。
//   理由：KeFlushIoBuffers 在 ARM64 上按 MDL 的虚拟地址还是按物理页维护缓存，参考没有写明；按虚拟地址维护时，没有系统
//   映射的 MDL 会对无效地址做缓存维护（paging.c 的 RkgPgCohFlush 同此处理）。两种次序下，缓存维护都早于映射给 GPU
//   （RkgKboCreate 在本函数返回之后才调 RkgVmMapKernel）与对这些页的第一次写入，效果相同。
// 没有内核映射的 BO（Kernel = FALSE）不做：本驱动没有这种调用者，用户态的显存是 WDDM 分配，页归 VidMm。
// IRQL：调用者在 PASSIVE；KeFlushIoBuffers 的要求是不高于 DISPATCH_LEVEL。
static volatile LONG RkgBoFlushLogged;

static VOID
RkgBoFlushAfterZero (PRKG_ENGINE Eng, RKG_BO *Bo)
{
  if (Eng->KboInit == RKG_KBO_INIT_NONE || Bo->KernelVa == NULL) {
    return;
  }
  KeFlushIoBuffers(Bo->Mdl, FALSE /* 把清零留下的脏行写回内存，之后设备读 */, TRUE /* DMA */);
  if (InterlockedExchange(&RkgBoFlushLogged, 1) == 0) {
    GpuLog('I', "gem: kernel buffers get a CPU cache flush after their pages are zeroed (KboInit %lu)", Eng->KboInit);
  }
}

_Use_decl_annotations_
NTSTATUS
RkgBoCreate (PRKG_ENGINE Eng, ULONG64 Size, ULONG Flags, BOOLEAN Kernel, RKG_BO **Out)
{
  PHYSICAL_ADDRESS Low;
  PHYSICAL_ADDRESS High;
  PHYSICAL_ADDRESS Skip;
  RKG_BO          *Bo;
  LONG64           Total;

  *Out = NULL;
  if (Size == 0 || (Size & (PAGE_SIZE - 1)) != 0) {
    return STATUS_INVALID_PARAMETER;
  }
  if (Size > RKGPU_BO_MAX_SIZE) {
    return STATUS_INSUFFICIENT_RESOURCES;            // 超过单 BO 上限 → ENOMEM
  }
  // 配额：全设备 BO 字节数，超额 ENOSPC
  Total = InterlockedAdd64(&Eng->BoBytes, (LONG64)Size);
  if ((ULONG64)Total > Eng->BoQuotaBytes) {
    InterlockedAdd64(&Eng->BoBytes, -(LONG64)Size);
    GpuLog('W', "gem: BO quota exceeded (%llu + %llu > %llu bytes)", (ULONG64)Total - Size, Size, Eng->BoQuotaBytes);
    return STATUS_QUOTA_EXCEEDED;
  }
  Bo = (RKG_BO *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*Bo), RKG_POOL_TAG);
  if (Bo == NULL) {
    InterlockedAdd64(&Eng->BoBytes, -(LONG64)Size);
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  // 后备页：创建时一次分配、常驻、由 Mm 清零（清零之后的 CPU 缓存维护见 RkgBoFlushAfterZero）；CPU 缓存类型三处一致 = WC，
  // 无法获得就失败
  Low.QuadPart = 0;
  High.QuadPart = (LONGLONG)RKG_BO_PA_HIGH;
  Skip.QuadPart = 0;
  Bo->Mdl = MmAllocatePagesForMdlEx(Low, High, Skip, (SIZE_T)Size, MmWriteCombined, MM_ALLOCATE_FULLY_REQUIRED);
  if (Bo->Mdl != NULL && MmGetMdlByteCount(Bo->Mdl) != Size) {
    MmFreePagesFromMdl(Bo->Mdl);
    ExFreePool(Bo->Mdl);
    Bo->Mdl = NULL;
  }
  if (Bo->Mdl == NULL) {
    ExFreePoolWithTag(Bo, RKG_POOL_TAG);
    InterlockedAdd64(&Eng->BoBytes, -(LONG64)Size);
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  if (Kernel) {
    Bo->KernelVa = MmMapLockedPagesSpecifyCache(Bo->Mdl, KernelMode, MmWriteCombined, NULL, FALSE,
                                               NormalPagePriority | MdlMappingNoExecute);
    if (Bo->KernelVa == NULL) {
      MmFreePagesFromMdl(Bo->Mdl);
      ExFreePool(Bo->Mdl);
      ExFreePoolWithTag(Bo, RKG_POOL_TAG);
      InterlockedAdd64(&Eng->BoBytes, -(LONG64)Size);
      return STATUS_INSUFFICIENT_RESOURCES;
    }
  }
  RkgBoFlushAfterZero(Eng, Bo);
  Bo->Ref = 1;
  Bo->Eng = Eng;
  Bo->Size = Size;
  Bo->CreateFlags = Flags;
  Bo->Kernel = Kernel;
  Bo->Bytes = Size;
  InterlockedIncrement64(&Eng->BoCount);
  if (Kernel) {
    InterlockedAdd64(&Eng->KernelBoBytes, (LONG64)Size);
  }
  *Out = Bo;
  return STATUS_SUCCESS;
}

_Use_decl_annotations_
VOID
RkgBoGet (RKG_BO *Bo)
{
  InterlockedIncrement(&Bo->Ref);
}

_Use_decl_annotations_
VOID
RkgBoPut (RKG_BO *Bo)
{
  PRKG_ENGINE Eng;

  if (Bo == NULL || InterlockedDecrement(&Bo->Ref) != 0) {
    return;
  }
  // 最后一个引用（内核持有者都没了）：释放页
  Eng = Bo->Eng;
  if (Bo->KernelVa != NULL) {
    MmUnmapLockedPages(Bo->KernelVa, Bo->Mdl);
  }
  MmFreePagesFromMdl(Bo->Mdl);
  ExFreePool(Bo->Mdl);
  InterlockedAdd64(&Eng->BoBytes, -(LONG64)Bo->Bytes);
  InterlockedDecrement64(&Eng->BoCount);
  if (Bo->Kernel) {
    InterlockedAdd64(&Eng->KernelBoBytes, -(LONG64)Bo->Bytes);
  }
  ExFreePoolWithTag(Bo, RKG_POOL_TAG);
}

// ---- 内核 BO 助手（panthor_kernel_bo_create / destroy 的建/拆顺序） --------------------------------------

_Use_decl_annotations_
NTSTATUS
RkgKboCreate (PRKG_ENGINE Eng, RKG_VM *Vm, ULONG Size, ULONG Flags, RKG_KBO **Out)
{
  RKG_KBO *Kbo;
  RKG_BO  *Bo;
  ULONG64  Bytes = ((ULONG64)Size + PAGE_SIZE - 1) & ~(ULONG64)(PAGE_SIZE - 1);
  ULONG64  GpuVa = 0;
  NTSTATUS St;

  *Out = NULL;
  if (Size == 0 || (Flags & ~(RKG_KBO_READONLY | RKG_KBO_NOEXEC | RKG_KBO_UNCACHED | RKG_KBO_NONSHARE)) != 0) {
    return STATUS_INVALID_PARAMETER;
  }
  Kbo = (RKG_KBO *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*Kbo), RKG_POOL_TAG);
  if (Kbo == NULL) {
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  // 分页 + 内核 WC 映射（内核 BO 不进句柄表、不能 mmap）
  St = RkgBoCreate(Eng, Bytes, RKGPU_PANTHOR_BO_NO_MMAP, TRUE, &Bo);
  if (!NT_SUCCESS(St)) {
    ExFreePoolWithTag(Kbo, RKG_POOL_TAG);
    return St;
  }
  if (Vm != NULL) {
    Bo->ExclVm = Vm;                                 // panthor_gem_create(..., exclusive_vm = vm)
    Bo->ExclVmSeq = Vm->Seq;
  }
  // 分 VA 并映射；AS 在用时 vm.c 做 LOCK/清缓存/UNLOCK。Vm != NULL 时 VA 来自 Vm 所属进程的内核对象预留区，PTE 写入
  // GPU 内核驱动的叶表（vm.c 的 RkgVmMapKernel）；进程没有预留区或叶表时失败（group.c、heap.c 的调用不变）
  St = RkgVmMapKernel(Eng, Vm, Bo, Flags, &GpuVa);
  if (!NT_SUCCESS(St)) {
    RkgBoPut(Bo);
    ExFreePoolWithTag(Kbo, RKG_POOL_TAG);
    return St;
  }
  if (Vm != NULL) {
    RkgVmGet(Vm);
  }
  Kbo->Bo = Bo;
  Kbo->Vm = Vm;
  Kbo->GpuVa = GpuVa;
  Kbo->Cpu = (volatile UCHAR *)Bo->KernelVa;
  Kbo->Size = (ULONG)Bytes;
  Kbo->Flags = Flags;
  *Out = Kbo;
  return STATUS_SUCCESS;
}

_Use_decl_annotations_
VOID
RkgKboDestroy (RKG_KBO *Kbo)
{
  RKG_VM *Vm;

  if (Kbo == NULL) {
    return;
  }
  Vm = Kbo->Vm;
  // panthor_kernel_bo_destroy：先解映射（含清缓存），再放 BO，最后放 VM
  RkgVmUnmapKernel(Kbo->Bo->Eng, Vm, Kbo->GpuVa, Kbo->Size);
  RkgBoPut(Kbo->Bo);
  if (Vm != NULL) {
    RkgVmPut(Vm);
  }
  ExFreePoolWithTag(Kbo, RKG_POOL_TAG);
}

// ---- 设备删除 ---------------------------------------------------------------------------------------------------------

// 设备删除（engine.c 的引擎上下文清理回调）：表页缓存、MCU 窗口分配器（vm.c 第一次用时建）。这时已没有并发者。
_Use_decl_annotations_
VOID
RkgGemEngineCleanup (PRKG_ENGINE Eng)
{
  RKG_TP_CACHE *C;

  C = (RKG_TP_CACHE *)InterlockedExchangePointer(&Eng->TablePages, NULL);
  if (C != NULL) {
    if (C->PagesInUse != 0) {
      GpuLog('W', "gem: %u page-table pages still in use at device removal; chunks kept", C->PagesInUse);
    } else {
      while (!IsListEmpty(&C->Chunks)) {
        RkgTpChunkFree(CONTAINING_RECORD(RemoveHeadList(&C->Chunks), RKG_TP_CHUNK, Link));
      }
      ExFreePoolWithTag(C, RKG_POOL_TAG);
    }
  }
  if (Eng->McuWinAlloc != NULL) {
    if (((VA_ALLOC *)Eng->McuWinAlloc)->Used.Count == 0) {
      ExFreePoolWithTag(Eng->McuWinAlloc, RKG_POOL_TAG);
    } else {
      GpuLog('W', "gem: %llu MCU window mappings still present at device removal; allocator kept",
             ((VA_ALLOC *)Eng->McuWinAlloc)->Used.Count);
    }
    Eng->McuWinAlloc = NULL;
  }
}
