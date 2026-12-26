// heap.c：tiler heap 池 / 创建 / 销毁 / 增长 / 退回 chunk，与 TILER_HEAP_CREATE、TILER_HEAP_DESTROY 两个 IOCTL。
// 文档：KMD-MEM-KBUF
// SPDX-License-Identifier: MIT
// Copyright 2023 Collabora ltd.
// Copyright (c) 2026 Meari
//
// 来源（GPL-2.0 or MIT，按 MIT 使用；保留版权行）：Linux drivers/gpu/drm/panthor/
//   * panthor_heap.c：panthor_free_heap_chunk / panthor_alloc_heap_chunk / panthor_free_heap_chunks /
//     panthor_alloc_heap_chunks / panthor_heap_destroy_locked / panthor_heap_destroy / panthor_heap_create /
//     panthor_heap_return_chunk / panthor_heap_grow / panthor_heap_pool_put / panthor_heap_pool_get /
//     panthor_heap_pool_create / panthor_heap_pool_destroy，逐个按原样写（函数名 → Rkg*，见各函数注释）；
//   * panthor_mmu.c：panthor_vm_get_heap_pool（:2126），以及 panthor_vm_destroy 里"销毁 heap 池"那三行（:1634-1637）；
//   * panthor_drv.c：panthor_ioctl_tiler_heap_create / _destroy（:1268、:1311）。
//
// 与 panthor 的差别（都不改语义）：
//  1. 池锁：panthor 是 rw_semaphore（grow 持读锁可并发，所以每个 heap 另有 heap->lock 护 chunk 表）。这里 grow 只在调度线程
//     一个线程里做，读锁的并发用不上：池锁用一个互斥锁（RKG_LOCK = KMUTEX），heap->lock 去掉（chunk 表都在池锁内改）。
//  2. 分 chunk 用调用者明确给的 VM（创建时是已取引用的 VM，增长时是池锁内读到的 pool->Vm），不在锁外读 pool->vm
//     （panthor 在锁外读，池被并发销毁时可能拿到 NULL）。
//  3. 增长/退回按 heap context 地址反算 id 时用创建时记下的 CtxVa，不解引用 pool->gpu_contexts（池销毁后它已释放），
//     并在池锁内做；池已销毁时 Heaps[] 已空，结果同 panthor：EINVAL。
//  4. RkgHeapPoolDestroy（panthor_vm_destroy 的三行）取下 Vm->HeapPool 后先放 Vm->HeapLock 再拆池：拆池要放内核 BO，
//     内核 BO 各持一个 VM 引用，持着 VM 自己的锁去放 VM 引用不安全；也免得 HeapLock 跨 HwGate。
//  5. chunk 头与 context 的 CPU 访问：内核 BO 的 CPU 映射是 WC，只做对齐的 8 字节 volatile 写。块头照 panthor 的
//     memset(hdr, 0, sizeof(*hdr)) 显式写零（8 个 64 位字），再改上一个初始块的 next（差别 10）；不依赖"新页是零页"。块的后备页在映射给 GPU
//     之前已做过 CPU 缓存维护（gem.c 的 RkgBoFlushAfterZero，对应 panthor 的 dma_map_sgtable），次序与 panthor 相同：
//     清零 → 缓存维护 → 映射给 GPU → 写块头。Parameters\KboInit = 0 时两步都不做（上板对照用）。
//  6. Parameters\KboInit = 2（上板实验，无参考）：每个新块的块头之后填成哨兵值（pfscene.h 的 RkgPfsHeapPoison），
//     用来判别"GPU 读了块里分块器没有写过的区域"。只填分块堆的块：其余内核缓冲（环、接口页、同步对象页、挂起缓冲、
//     堆上下文）的初始内容是协议的一部分，必须是 0。
//  7. RkgHeapGrow 把配额用尽（ENOSPC）也报 ENOMEM：panthor 没有配额，分配失败一律 -ENOMEM，调度线程据此回复 0 让固件
//     等片元作业，而不是把队列判死。
//  8. 没有 panthor_heap_pool_size（fdinfo 统计）：没有调用者；内核 BO 字节数已计入 DEVICE_INFO.kernel_bo_bytes。
//  9. TILER_HEAP_CREATE/DESTROY 的入口接 WDDM Escape（RkgHeapEscCreate/Destroy，Vm 由 escape.c 按 hDevice →
//     hKmdProcess 定位后传入）；handle 出参 = 进程内 heap id（不用 vm_id << 16 | id，每进程一个池已唯一）；
//     vm_id 入参非 0 时拒绝（调用方填 0）。
//
// 与 panthor 不同、照 kbase（csf/mali_kbase_csf_tiler_heap.c、csf/mali_kbase_csf_heap_context_alloc.c）的两处。两份参考
// 在这两处不同，Arm 的内核驱动是这颗 GPU 的厂商实现，按它写：
// 10. chunk 表与初始链的方向：kbase 的 init_chunk 把新 chunk 挂到表尾，link_chunk 把上一个 chunk 的 next 改指新 chunk，
//     首块取表头（最早分配的那个）；panthor 头插，新 chunk 的 next 指向上一个，首块取最后分配的那个。增长出来的 chunk
//     两者都不链，这里照 kbase 挂到表尾。两种链都从首块出发走完全部初始 chunk，固件看到的块数与块大小相同。
// 11. heap context 的 GPU 页属性：kbase 分 heap context 时不带 BASE_MEM_COHERENT_LOCAL，页表项的共享属性是不共享
//     （SH = 0）；chunk 带它，是内部共享。panthor 两者都按缓存映射，都是内部共享。Parameters\HeapCtxShare = 1 时
//     heap context 改回内部共享（上板对照，见 RKG_HEAP_CTX_SHARE_*）。
//
// 锁序（本文件引入的两把锁，都在 HwGate 之外）：Vm->HeapLock → 池锁 → HwGate（RkgKboCreate/Destroy 内部）→ Vm->Lock …
// 复位线程持 HwGate 独占时不取得这两把锁。调用者不得持 SchedLock、Vm->Lock、McuWinLock、AsLock、File->Lock（同内核 BO 助手）。
#include "heap.h"
#include "pfscene.h"     // 哨兵值（RkgPfsHeapPoisonFill）；纯函数，主机单测编同一份

C_ASSERT(RKG_PFS_HEAP_HDR_WORDS * sizeof(ULONG64) == JS_HEAP_CHUNK_HDR_SIZE);

// panthor_heap_ctx_stride：ALIGN(HEAP_CONTEXT_SIZE, GPU_L2_FEATURES_LINE_SIZE(l2_features))
static ULONG
RkgHeapCtxStride (PRKG_ENGINE Eng)
{
  return JsHeapCtxStride(Eng->GpuInfo.l2_features);
}

// ---- chunk（panthor_free_heap_chunk / panthor_alloc_heap_chunk） -------------------------------------------------------

static volatile LONG RkgHeapPoisonLogged;            // KboInit = 2 的首行写过没有

// 持池锁（或池还没公开）
static VOID
RkgHeapFreeChunk (RKG_HEAP *Heap, RKG_HEAP_CHUNK *Chunk)
{
  RemoveEntryList(&Chunk->Link);
  Heap->ChunkCount--;
  RkgKboDestroy(Chunk->Kbo);
  ExFreePoolWithTag(Chunk, RKG_POOL_TAG);
}

// 分一个 chunk 挂到表尾（文件头差别 10，照 kbase 的 init_chunk 与 link_chunk）。Initial：表里已有的最后一个 chunk 的 next
// 改指新 chunk，所以表头（最早分配的那个）就是 first_heap_chunk，沿 next 能走完全部初始 chunk；增长出来的 chunk 不链
// （next = 0，它的地址经 TILER_OOM 的回复交给固件）。持池锁（或 heap 还没进池）。
static NTSTATUS
RkgHeapAllocChunk (RKG_HEAP_POOL *Pool, RKG_VM *Vm, RKG_HEAP *Heap, BOOLEAN Initial)
{
  RKG_HEAP_CHUNK *Chunk;
  NTSTATUS        St;

  Chunk = (RKG_HEAP_CHUNK *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*Chunk), RKG_POOL_TAG);
  if (Chunk == NULL) {
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  // panthor_kernel_bo_create(ptdev, pool->vm, chunk_size, DRM_PANTHOR_BO_NO_MMAP, DRM_PANTHOR_VM_BIND_OP_MAP_NOEXEC, AUTO_VA)
  St = RkgKboCreate(Pool->Eng, Vm, Heap->ChunkSize, RKG_KBO_NOEXEC, &Chunk->Kbo);
  if (!NT_SUCCESS(St)) {
    ExFreePoolWithTag(Chunk, RKG_POOL_TAG);
    return St;
  }
  Chunk->Seq = (ULONG)InterlockedIncrement(&Pool->ChunkSeq);
  // memset(hdr, 0, sizeof(*hdr))：块头显式写零（文件头差别 5）。KboInit = 2 时整块填哨兵、块头写零（差别 6），填完对这些页
  // 再做一次 CPU 缓存维护（写合并映射的写不进 CPU 缓存，这一步只为与缺省路径的次序一致）。块此时还没有链进堆，
  // 也没有交给固件，没有别的访问者。
  if (Pool->Eng->KboInit == RKG_KBO_INIT_POISON) {
    RkgPfsHeapPoisonFill((volatile uint64_t *)Chunk->Kbo->Cpu, Heap->ChunkSize / sizeof(ULONG64), Chunk->Seq);
    GpuBarrier();
    KeFlushIoBuffers(Chunk->Kbo->Bo->Mdl, FALSE, TRUE);
    if (InterlockedExchange(&RkgHeapPoisonLogged, 1) == 0) {
      GpuLog('W', "heap: KboInit 2: every new tiler heap chunk is filled with sentinel words 0x%llx + (chunk seq << 24) + "
             "offset after its 64-byte header (first: vm %u chunk seq %lu at %llx, %u bytes)", RKG_PFS_POISON_HEAP_BASE,
             Vm->Id, Chunk->Seq, Chunk->Kbo->GpuVa, Heap->ChunkSize);
    }
  } else if (Pool->Eng->KboInit != RKG_KBO_INIT_NONE) {
    volatile ULONG64 *Hdr = (volatile ULONG64 *)Chunk->Kbo->Cpu;
    ULONG             w;

    for (w = 0; w < JS_HEAP_CHUNK_HDR_SIZE / sizeof(ULONG64); w++) {
      Hdr[w] = 0;
    }
  }
  // 初始 chunk 且表非空：上一个（表尾）chunk 的 next = 新 chunk 的编码地址（kbase 的 link_chunk：
  // *prev_hdr = encode_chunk_ptr(heap->chunk_size, chunk->gpu_va)）。上一个 chunk 还没有交给用户态，没有别的访问者
  if (Initial && !IsListEmpty(&Heap->Chunks)) {
    RKG_HEAP_CHUNK *Prev = CONTAINING_RECORD(Heap->Chunks.Blink, RKG_HEAP_CHUNK, Link);

    *(volatile ULONG64 *)Prev->Kbo->Cpu = JsHeapChunkEncode(Chunk->Kbo->GpuVa, Heap->ChunkSize);
  }
  if (Pool->Eng->KboInit != RKG_KBO_INIT_NONE) {
    GpuBarrier();                                    // 块头的写在块地址交给固件（增长的回复）或用户态之前到达内存（WC）
  }
  InsertTailList(&Heap->Chunks, &Chunk->Link);
  Heap->ChunkCount++;
  return STATUS_SUCCESS;
}

// panthor_free_heap_chunks
static VOID
RkgHeapFreeChunks (RKG_HEAP *Heap)
{
  while (!IsListEmpty(&Heap->Chunks)) {
    RkgHeapFreeChunk(Heap, CONTAINING_RECORD(Heap->Chunks.Flink, RKG_HEAP_CHUNK, Link));
  }
}

// panthor_alloc_heap_chunks
static NTSTATUS
RkgHeapAllocChunks (RKG_HEAP_POOL *Pool, RKG_VM *Vm, RKG_HEAP *Heap, ULONG Count)
{
  NTSTATUS St;
  ULONG    i;

  for (i = 0; i < Count; i++) {
    St = RkgHeapAllocChunk(Pool, Vm, Heap, TRUE);
    if (!NT_SUCCESS(St)) {
      return St;
    }
  }
  return STATUS_SUCCESS;
}

// ---- heap（panthor_heap_destroy_locked / panthor_heap_create） ----------------------------------------------------------

// 持池锁。Handle 是 heap id（TILER_HEAP_DESTROY 的 handle 低 16 位，xa_erase 对不存在的下标返回 NULL → -EINVAL）
static NTSTATUS
RkgHeapDestroyLocked (RKG_HEAP_POOL *Pool, ULONG Handle)
{
  RKG_HEAP *Heap;

  if (Handle >= JS_HEAP_MAX_PER_POOL || Pool->Heaps[Handle] == NULL) {
    return STATUS_INVALID_PARAMETER;
  }
  Heap = Pool->Heaps[Handle];
  Pool->Heaps[Handle] = NULL;
  if (Heap->RefusedCount != 0) {
    // 被拒的第一次已在 RkgHeapGrow 写过原因，此后只计数；这里给出总数，可据此估计增量渲染触发的次数
    GpuLog('I', "heap: vm %u heap %u destroyed after %u refused grow request(s) (%u of %u chunks, target %u)",
           (Pool->Vm != NULL) ? Pool->Vm->Id : 0, Handle, Heap->RefusedCount, Heap->ChunkCount, Heap->MaxChunks,
           Heap->TargetInFlight);
  }
  RkgHeapFreeChunks(Heap);
  ExFreePoolWithTag(Heap, RKG_POOL_TAG);
  return STATUS_SUCCESS;
}

// panthor_heap_create：成功返回 heap id 与两个 GPU 地址。chunk 在池锁外分（池锁只护 xa 插入），池在此期间被销毁 → EINVAL。
static NTSTATUS
RkgHeapCreate (RKG_HEAP_POOL *Pool, ULONG InitialChunkCount, ULONG ChunkSize, ULONG MaxChunks, ULONG TargetInFlight,
               PULONG Id, PULONG64 HeapCtxGpuVa, PULONG64 FirstChunkGpuVa)
{
  RKG_HEAP       *Heap;
  RKG_HEAP_CHUNK *First;
  RKG_VM         *Vm;
  NTSTATUS        St;
  ULONG           i;

  // initial_chunk_count == 0、> max_chunks、chunk_size 不是页对齐或不在 [128K, 8M] → -EINVAL
  if (JsHeapCheckCreate(InitialChunkCount, ChunkSize, MaxChunks) != JS_OK) {
    return STATUS_INVALID_PARAMETER;
  }
  RkgLockAcquire(&Pool->Lock);
  Vm = Pool->Vm;
  if (Vm != NULL) {
    RkgVmGet(Vm);
  }
  RkgLockRelease(&Pool->Lock);
  if (Vm == NULL) {
    return STATUS_INVALID_PARAMETER;                 // 池已销毁，不能再建 heap
  }

  Heap = (RKG_HEAP *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*Heap), RKG_POOL_TAG);
  if (Heap == NULL) {
    RkgVmPut(Vm);
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  InitializeListHead(&Heap->Chunks);
  Heap->ChunkSize = ChunkSize;
  Heap->MaxChunks = MaxChunks;
  Heap->TargetInFlight = TargetInFlight;

  St = RkgHeapAllocChunks(Pool, Vm, Heap, InitialChunkCount);
  if (NT_SUCCESS(St)) {
    // kbase：list_first_entry(&heap->chunks_list, ...)，即最早分配的初始 chunk（链的起点）
    First = CONTAINING_RECORD(Heap->Chunks.Flink, RKG_HEAP_CHUNK, Link);
    *FirstChunkGpuVa = First->Kbo->GpuVa;

    RkgLockAcquire(&Pool->Lock);
    if (Pool->Vm == NULL) {
      St = STATUS_INVALID_PARAMETER;                 // 池在分 chunk 期间被销毁
    } else {
      // xa_alloc(XA_LIMIT(0, MAX_HEAPS_PER_POOL - 1))：取最小空位；满 → -EBUSY
      St = STATUS_DEVICE_BUSY;
      for (i = 0; i < JS_HEAP_MAX_PER_POOL; i++) {
        if (Pool->Heaps[i] == NULL) {
          volatile ULONG64 *Ctx = (volatile ULONG64 *)(Pool->Ctx->Cpu + (ULONG64)i * Pool->CtxStride);
          ULONG             w;

          Pool->Heaps[i] = Heap;
          for (w = 0; w < Pool->CtxStride / sizeof(ULONG64); w++) {
            Ctx[w] = 0;                              // memset(gpu_ctx, 0, panthor_heap_ctx_stride(ptdev))
          }
          *HeapCtxGpuVa = Pool->CtxVa + (ULONG64)i * Pool->CtxStride;
          *Id = i;
          St = STATUS_SUCCESS;
          break;
        }
      }
    }
    RkgLockRelease(&Pool->Lock);
  }
  if (!NT_SUCCESS(St)) {
    RkgHeapFreeChunks(Heap);
    ExFreePoolWithTag(Heap, RKG_POOL_TAG);
  } else {
    GpuBarrier();                                    // chunk 头的 next、清零的 context 在用户提交之前落到内存（WC）
  }
  RkgVmPut(Vm);
  return St;
}

// ---- 调度线程用（panthor_heap_return_chunk / panthor_heap_grow） --------------------------------------------------------

_Use_decl_annotations_
NTSTATUS
RkgHeapReturnChunk (RKG_HEAP_POOL *Pool, ULONG64 HeapGpuVa, ULONG64 ChunkGpuVa)
{
  RKG_HEAP       *Heap = NULL;
  RKG_HEAP_CHUNK *Removed = NULL;
  LIST_ENTRY     *E;
  CSF_U32         HeapId;
  NTSTATUS        St = STATUS_INVALID_PARAMETER;

  RkgLockAcquire(&Pool->Lock);
  // offset > U32_MAX || heap_id >= MAX_HEAPS_PER_POOL → -EINVAL；xa_load 为空 → -EINVAL
  if (JsHeapIdFromCtx(HeapGpuVa, Pool->CtxVa, Pool->CtxStride, &HeapId) == JS_OK && (Heap = Pool->Heaps[HeapId]) != NULL) {
    ChunkGpuVa &= ~0xFFFull;                         // chunk_gpu_va &= GENMASK_ULL(63, 12)
    for (E = Heap->Chunks.Flink; E != &Heap->Chunks; E = E->Flink) {
      RKG_HEAP_CHUNK *Chunk = CONTAINING_RECORD(E, RKG_HEAP_CHUNK, Link);

      if (Chunk->Kbo->GpuVa == ChunkGpuVa) {
        Removed = Chunk;
        break;
      }
    }
    if (Removed != NULL) {
      RkgHeapFreeChunk(Heap, Removed);
      St = STATUS_SUCCESS;
    }
  }
  RkgLockRelease(&Pool->Lock);
  return St;
}

// 每次回复 0 写的诊断行（'D'），持池锁。用途：堆用满之后固件反复请求新块时，从日志看出两次请求相隔多久、
// 固件的堆状态有没有变化，据此判断增量渲染是否把块交还给了堆。
//  1. 每次一行：序号、与上一次相隔的毫秒数、正在执行的 render pass 数、待完成片元数、heap context 的 4 个 64 位字。
//     heap context 由固件读写，格式不公开（panthor 与 kbase 都只清零、不解释），这里原样写出，只用于前后对照。
//  2. 前 RKG_HEAP_REFUSAL_DUMP_MAX 次另写各 chunk 头的 next：每项是 chunk 地址与 next 各右移 12 位的十六进制值，中间一个
//     大于号；按分配次序从旧到新，每行 16 项。chunk 头由固件与平铺器改写，next 把 chunk 连成链，对照两次的取值可以看出链有没有重排。
// 读到的是内存里的值：GPU 一侧对这些页的映射可缓存，GPU 缓存里尚未写回的内容读不到，取值可能比 GPU 看到的旧。
#define RKG_HEAP_REFUSAL_DUMP_MAX   4u
#define RKG_HEAP_REFUSAL_DUMP_ROW   16u

static VOID
RkgHeapLogRefusal (RKG_HEAP_POOL *Pool, RKG_HEAP *Heap, CSF_U32 HeapId, ULONG RenderpassesInFlight, ULONG PendingFragCount)
{
  ULONG64           Now = GpuNow100ns();
  ULONG64           GapMs = (Heap->LastRefusal != 0 && Now > Heap->LastRefusal) ? (Now - Heap->LastRefusal) / 10000u : 0;
  volatile ULONG64 *Ctx = (Pool->Ctx != NULL) ? (volatile ULONG64 *)(Pool->Ctx->Cpu + (ULONG64)HeapId * Pool->CtxStride) : NULL;
  ULONG             VmId = (Pool->Vm != NULL) ? Pool->Vm->Id : 0;

  Heap->LastRefusal = Now;
  GpuLog('D', "heap: vm %u heap %u refusal #%u, %llu ms after the previous one: %u render pass(es) in flight, %u fragment "
         "job(s) pending; context %016llx %016llx %016llx %016llx", VmId, HeapId, Heap->RefusedCount, GapMs,
         RenderpassesInFlight, PendingFragCount, (Ctx != NULL) ? Ctx[0] : 0, (Ctx != NULL) ? Ctx[1] : 0,
         (Ctx != NULL) ? Ctx[2] : 0, (Ctx != NULL) ? Ctx[3] : 0);
  if (Heap->RefusedCount <= RKG_HEAP_REFUSAL_DUMP_MAX) {
    CHAR        Row[RKG_HEAP_REFUSAL_DUMP_ROW * 24u];
    size_t      Len = 0;
    ULONG       Index = 0;
    ULONG       First = 0;
    LIST_ENTRY *E;

    Row[0] = '\0';
    for (E = Heap->Chunks.Flink; E != &Heap->Chunks; E = E->Flink) {
      RKG_HEAP_CHUNK *Chunk = CONTAINING_RECORD(E, RKG_HEAP_CHUNK, Link);
      ULONG64         Next = *(volatile ULONG64 *)Chunk->Kbo->Cpu;

      if (Len < sizeof(Row)) {
        (VOID)RtlStringCbPrintfA(Row + Len, sizeof(Row) - Len, "%llx>%llx ", Chunk->Kbo->GpuVa >> 12, Next >> 12);
        (VOID)RtlStringCbLengthA(Row, sizeof(Row), &Len);
      }
      Index++;
      if (Index - First == RKG_HEAP_REFUSAL_DUMP_ROW || E->Flink == &Heap->Chunks) {
        GpuLog('D', "heap: vm %u heap %u refusal #%u chunk headers [%u..%u] (oldest first, va>>12 > next>>12): %s", VmId,
               HeapId, Heap->RefusedCount, First, Index - 1, Row);
        First = Index;
        Len = 0;
        Row[0] = '\0';
      }
    }
  }
}

// 返回：0 = 分到新 chunk（*NewChunkGpuVa 是编码后的地址）；ENOMEM = 到了 max_chunks / 未完成 render pass 超过 target /
// 分配失败（调度线程回复 0）；EINVAL = 参数不对（heap context 地址不属于本池或 heap 不存在，调度线程判该队列 fatal）。
// PendingFragCount 不参与判定（panthor_heap_grow 同样不用它），只写进被拒的日志行
_Use_decl_annotations_
NTSTATUS
RkgHeapGrow (RKG_HEAP_POOL *Pool, ULONG64 HeapGpuVa, ULONG RenderpassesInFlight, ULONG PendingFragCount,
             PULONG64 NewChunkGpuVa)
{
  RKG_HEAP       *Heap = NULL;
  RKG_HEAP_CHUNK *Chunk;
  CSF_U32         HeapId;
  CSF_U32         Refusal;
  NTSTATUS        St;

  *NewChunkGpuVa = 0;
  RkgLockAcquire(&Pool->Lock);
  if (JsHeapIdFromCtx(HeapGpuVa, Pool->CtxVa, Pool->CtxStride, &HeapId) != JS_OK || (Heap = Pool->Heaps[HeapId]) == NULL) {
    St = STATUS_INVALID_PARAMETER;
  } else if ((Refusal = JsHeapGrowRefusal(RenderpassesInFlight, Heap->TargetInFlight, Heap->ChunkCount, Heap->MaxChunks)) !=
             JS_HEAP_REFUSE_NONE) {
    // 到了 chunk 上限或未完成 render pass 目标：回复 0 让固件另想办法。有片元作业待完成时固件先等它们放回 chunk；
    // 否则固件调用户态在命令流里登记的 tiler OOM 异常处理程序（SET_EXCEPTION_HANDLER），先画掉已分箱的部分
    // （增量渲染）再回收 chunk。这是 panthor 的约定，内核不知道用户态是否登记了处理程序；增量渲染出错时
    // 页错误紧跟在这一行之后，所以每个原因第一次出现时写一行
    Heap->RefusedCount++;
    if (JsHeapRefusalFirst(&Heap->RefusedLogged, Refusal)) {
      GpuLog('I', "heap: vm %u heap %u not grown (%s): %u of %u chunks, %u render pass(es) in flight (target %u), %u "
             "fragment job(s) pending; replying with no chunk, the firmware waits for fragment jobs or runs the tiler "
             "OOM exception handler (incremental rendering); later refusals of this heap are only counted",
             Pool->Vm->Id, HeapId,
             (Refusal == JS_HEAP_REFUSE_MAX)        ? "chunk limit reached"
             : (Refusal == JS_HEAP_REFUSE_INFLIGHT) ? "render passes in flight above target"
                                                    : "chunk limit reached, render passes in flight above target",
             Heap->ChunkCount, Heap->MaxChunks, RenderpassesInFlight, Heap->TargetInFlight, PendingFragCount);
    }
    RkgHeapLogRefusal(Pool, Heap, HeapId, RenderpassesInFlight, PendingFragCount);
    St = STATUS_INSUFFICIENT_RESOURCES;
  } else {
    // Heaps[] 非空说明池没销毁，Pool->Vm 有效（panthor 的 FIXME：这里走的是会阻塞的分配路径）
    St = RkgHeapAllocChunk(Pool, Pool->Vm, Heap, FALSE);
    if (NT_SUCCESS(St)) {
      Chunk = CONTAINING_RECORD(Heap->Chunks.Blink, RKG_HEAP_CHUNK, Link);   // 新 chunk 在表尾
      *NewChunkGpuVa = JsHeapChunkEncode(Chunk->Kbo->GpuVa, Heap->ChunkSize);
      GpuLog('D', "heap: vm %u heap %u grew to %u chunks (in flight %u), new chunk %llx", Pool->Vm->Id, HeapId,
             Heap->ChunkCount, RenderpassesInFlight, Chunk->Kbo->GpuVa);
    } else if (St == STATUS_QUOTA_EXCEEDED) {
      St = STATUS_INSUFFICIENT_RESOURCES;            // 文件头差别 7
    }
  }
  RkgLockRelease(&Pool->Lock);
  return St;
}

// ---- 池（panthor_heap_pool_put / _create / _destroy；panthor_vm_get_heap_pool） -------------------------------------------

static VOID
RkgHeapPoolFree (RKG_HEAP_POOL *Pool)
{
  ExFreePoolWithTag(Pool, RKG_POOL_TAG);           // Lock 是 KMUTEX，没有可删除的内核对象
}

_Use_decl_annotations_
VOID
RkgHeapPoolPut (RKG_HEAP_POOL *Pool)
{
  if (Pool != NULL && InterlockedDecrement(&Pool->Ref) == 0) {
    RkgHeapPoolFree(Pool);                           // panthor_heap_pool_release：xa_destroy + kfree
  }
}

// panthor_heap_pool_create：每 VM 最多 128 个 heap context，pool BO 放在该 VM 的内核区
static NTSTATUS
RkgHeapPoolCreate (PRKG_ENGINE Eng, RKG_VM *Vm, RKG_HEAP_POOL **Out)
{
  RKG_HEAP_POOL *Pool;
  ULONG          BoSize;
  ULONG          CtxFlags;
  NTSTATUS       St;

  *Out = NULL;
  Pool = (RKG_HEAP_POOL *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*Pool), RKG_POOL_TAG);
  if (Pool == NULL) {
    return STATUS_INSUFFICIENT_RESOURCES;
  }
  // 弱引用：池属于 VM，只要池在，VM 就在
  Pool->Vm = Vm;
  Pool->Eng = Eng;
  Pool->Ref = 1;
  Pool->CtxStride = RkgHeapCtxStride(Eng);
  RkgLockInit(&Pool->Lock);                        // KMUTEX 初始化（不会失败）
  if (Pool->CtxStride < JS_HEAP_CONTEXT_SIZE || (Pool->CtxStride % sizeof(ULONG64)) != 0) {
    RkgHeapPoolFree(Pool);
    return STATUS_DEVICE_HARDWARE_ERROR;             // L2_FEATURES 的行大小不合理（本板 64 B）
  }
  BoSize = (JS_HEAP_MAX_PER_POOL * Pool->CtxStride + PAGE_SIZE - 1) & ~(ULONG)(PAGE_SIZE - 1);
  // 文件头差别 11：缺省照 kbase 映射成不共享；HeapCtxShare = 1 时照 panthor 映射成内部共享
  CtxFlags = RKG_KBO_NOEXEC | ((Eng->HeapCtxShare == RKG_HEAP_CTX_SHARE_INNER) ? 0u : RKG_KBO_NONSHARE);
  St = RkgKboCreate(Eng, Vm, BoSize, CtxFlags, &Pool->Ctx);
  if (!NT_SUCCESS(St)) {
    RkgHeapPoolFree(Pool);                           // 还没公开、没有 heap：直接释放（panthor 走 pool_destroy，效果相同）
    return St;
  }
  Pool->CtxVa = Pool->Ctx->GpuVa;
  GpuLog('D', "heap: vm %u pool created: contexts %llx (%u x %u B, %s)", Vm->Id, Pool->CtxVa, JS_HEAP_MAX_PER_POOL,
         Pool->CtxStride, ((CtxFlags & RKG_KBO_NONSHARE) != 0) ? "non-shareable" : "inner shareable");
  *Out = Pool;
  return STATUS_SUCCESS;
}

// panthor_heap_pool_destroy：销毁全部 heap 与 pool BO，置"已销毁"（Vm = NULL），放掉 VM 那一个引用；对象等最后一个引用再释放
static VOID
RkgHeapPoolTeardown (RKG_HEAP_POOL *Pool)
{
  ULONG i;

  RkgLockAcquire(&Pool->Lock);
  for (i = 0; i < JS_HEAP_MAX_PER_POOL; i++) {
    if (Pool->Heaps[i] != NULL) {
      (VOID)RkgHeapDestroyLocked(Pool, i);
    }
  }
  if (Pool->Ctx != NULL) {
    RkgKboDestroy(Pool->Ctx);
    Pool->Ctx = NULL;
  }
  Pool->Vm = NULL;                                   // 表明池已被销毁。
  RkgLockRelease(&Pool->Lock);
  RkgHeapPoolPut(Pool);
}

// panthor_vm_get_heap_pool：Create = TRUE 时没有就建（VM 已 Destroyed → EINVAL）；Create = FALSE 时没有 → ENOENT。带一个引用。
_Use_decl_annotations_
NTSTATUS
RkgVmGetHeapPool (RKG_VM *Vm, BOOLEAN Create, RKG_HEAP_POOL **Out)
{
  RKG_HEAP_POOL *Pool = NULL;
  NTSTATUS       St = STATUS_SUCCESS;

  RkgLockAcquire(&Vm->HeapLock);
  if (Vm->HeapPool == NULL && Create) {
    St = Vm->Destroyed ? STATUS_INVALID_PARAMETER : RkgHeapPoolCreate(Vm->Eng, Vm, &Pool);
    if (NT_SUCCESS(St)) {
      InterlockedIncrement(&Pool->Ref);              // vm->heaps.pool = panthor_heap_pool_get(pool)
      Vm->HeapPool = Pool;
    }
  } else {
    Pool = Vm->HeapPool;
    if (Pool != NULL) {
      InterlockedIncrement(&Pool->Ref);
    } else {
      St = STATUS_NOT_FOUND;                         // -ENOENT
    }
  }
  RkgLockRelease(&Vm->HeapLock);
  *Out = NT_SUCCESS(St) ? Pool : NULL;
  return St;
}

// panthor_vm_destroy 的三行（mutex_lock(heaps.lock); panthor_heap_pool_destroy(pool); heaps.pool = NULL）。幂等：
// VM_DESTROY、文件清理④、最后一个引用（HeapPool 仍非空时）都会调；HeapPool 已是 NULL 就什么都不做（文件头差别 4）。
_Use_decl_annotations_
VOID
RkgHeapPoolDestroy (RKG_VM *Vm)
{
  RKG_HEAP_POOL *Pool;

  RkgLockAcquire(&Vm->HeapLock);
  Pool = Vm->HeapPool;
  Vm->HeapPool = NULL;
  RkgLockRelease(&Vm->HeapLock);
  if (Pool != NULL) {
    RkgHeapPoolTeardown(Pool);
  }
}

// ---- Escape 入口（panthor_ioctl_tiler_heap_create / _destroy） ----------------------------------------------------------
// 进程由 escape.c 按 hDevice → hKmdProcess 定位，Vm 取好传入
//（escape.c 持引用期间调用）。vm_id 入参保留（调用方填 0），非 0 时返回 EINVAL；handle 出参 = heap id
//（0..JS_HEAP_MAX_PER_POOL-1，不用 vm_id << 16 | id——每进程一个池，id 在进程内已唯一）；DESTROY 按它直接销毁。

_Use_decl_annotations_
NTSTATUS
RkgHeapEscCreate (RKG_VM *Vm, struct rkgpu_panthor_tiler_heap_create *Args)
{
  RKG_HEAP_POOL *Pool;
  ULONG          Id = 0;
  NTSTATUS       St;

  if (Args->vm_id != 0) {
    return STATUS_INVALID_PARAMETER;
  }
  St = RkgVmGetHeapPool(Vm, TRUE, &Pool);
  if (NT_SUCCESS(St)) {
    St = RkgHeapCreate(Pool, Args->initial_chunk_count, Args->chunk_size, Args->max_chunks, Args->target_in_flight, &Id,
                       &Args->tiler_heap_ctx_gpu_va, &Args->first_heap_chunk_gpu_va);
    if (NT_SUCCESS(St)) {
      Args->handle = Id;                                // 进程内 heap id（DESTROY 传返回它）
      GpuLog('D', "heap: vm %u heap %u created: %u x %u KiB (max %u, target %u), ctx %llx first chunk %llx", Vm->Id, Id,
             Args->initial_chunk_count, Args->chunk_size >> 10, Args->max_chunks, Args->target_in_flight,
             Args->tiler_heap_ctx_gpu_va, Args->first_heap_chunk_gpu_va);
    }
    RkgHeapPoolPut(Pool);
  }
  return St;
}

_Use_decl_annotations_
NTSTATUS
RkgHeapEscDestroy (RKG_VM *Vm, struct rkgpu_panthor_tiler_heap_destroy *Args)
{
  RKG_HEAP_POOL *Pool;
  NTSTATUS       St;

  if (Args->pad != 0) {
    return STATUS_INVALID_PARAMETER;
  }
  St = RkgVmGetHeapPool(Vm, FALSE, &Pool);
  if (NT_SUCCESS(St)) {
    // panthor_heap_destroy：写锁内 destroy_locked
    RkgLockAcquire(&Pool->Lock);
    St = RkgHeapDestroyLocked(Pool, Args->handle);
    RkgLockRelease(&Pool->Lock);
    if (NT_SUCCESS(St)) {
      GpuLog('D', "heap: vm %u heap %u destroyed", Vm->Id, Args->handle);
    }
    RkgHeapPoolPut(Pool);
  }
  return St;
}

// ---- 页错误时的堆现场（vm.c 调：开关 Parameters\PfScan 开时随现场扫描写，关时缺省写每次设备启动的前几次） ------------
// 无参考：panthor 的页错误处理不读堆。用途是在离线判读时回答两个问题：出错地址附近的值是否存在某个块里（RkgHeapPfFind
// 给命中处定归属，只在现场扫描时用），以及出错时堆上下文与各块头的内容（RkgHeapPfLog）。只读，不改堆的状态，也不扫
// 内存：每个堆一行上下文加每块一行块头。块头与上下文经内核的写合并映射读；调用时出错的地址空间已停用，停用时清过
// GPU 缓存，GPU 写过的内容已在内存里。
// 锁：Vm->HeapLock（RkgVmGetHeapPool 内部）→ 池锁，与本文件其余入口相同；调用者不持 HwGate 与调度锁。

_Use_decl_annotations_
BOOLEAN
RkgHeapPfFind (RKG_VM *Vm, ULONG64 Va, PULONG HeapId, PULONG ChunkSeq, PULONG64 ChunkVa)
{
  RKG_HEAP_POOL *Pool;
  BOOLEAN        Found = FALSE;
  ULONG          i;

  *HeapId = 0;
  *ChunkSeq = 0;
  *ChunkVa = 0;
  if (!NT_SUCCESS(RkgVmGetHeapPool(Vm, FALSE, &Pool))) {
    return FALSE;
  }
  RkgLockAcquire(&Pool->Lock);
  for (i = 0; i < JS_HEAP_MAX_PER_POOL && !Found; i++) {
    RKG_HEAP   *Heap = Pool->Heaps[i];
    LIST_ENTRY *E;

    if (Heap == NULL) {
      continue;
    }
    for (E = Heap->Chunks.Flink; E != &Heap->Chunks; E = E->Flink) {
      RKG_HEAP_CHUNK *Chunk = CONTAINING_RECORD(E, RKG_HEAP_CHUNK, Link);

      if (Va >= Chunk->Kbo->GpuVa && Va - Chunk->Kbo->GpuVa < Heap->ChunkSize) {
        *HeapId = i;
        *ChunkSeq = Chunk->Seq;
        *ChunkVa = Chunk->Kbo->GpuVa;
        Found = TRUE;
        break;
      }
    }
  }
  RkgLockRelease(&Pool->Lock);
  RkgHeapPoolPut(Pool);
  return Found;
}

_Use_decl_annotations_
VOID
RkgHeapPfLog (RKG_VM *Vm, PCSTR Tag, ULONG Nth, ULONG64 FaultVa)
{
  RKG_HEAP_POOL *Pool;
  ULONG          Heaps = 0;
  ULONG          Limit = (Vm->Eng->PfHeapAll != 0) ? RKG_HEAP_PF_CHUNKS_ALL : RKG_HEAP_PF_CHUNKS_MAX;   // Parameters\PfHeapAll
  ULONG          i;

  if (!NT_SUCCESS(RkgVmGetHeapPool(Vm, FALSE, &Pool))) {
    GpuLog('W', "%s #%lu heap: vm %u has no tiler heap pool (fault va %llx)", Tag, Nth, Vm->Id, FaultVa);
    return;
  }
  RkgLockAcquire(&Pool->Lock);
  for (i = 0; i < JS_HEAP_MAX_PER_POOL && Pool->Ctx != NULL; i++) {
    RKG_HEAP         *Heap = Pool->Heaps[i];
    volatile ULONG64 *Ctx;
    LIST_ENTRY       *E;
    ULONG64           W[8];
    ULONG             CtxWords = Pool->CtxStride / (ULONG)sizeof(ULONG64);
    ULONG             Shown = 0;
    ULONG             w;

    if (Heap == NULL) {
      continue;
    }
    Heaps++;
    Ctx = (volatile ULONG64 *)(Pool->Ctx->Cpu + (ULONG64)i * Pool->CtxStride);
    RtlZeroMemory(W, sizeof(W));
    for (w = 0; w < CtxWords && w < RTL_NUMBER_OF(W); w++) {
      W[w] = Ctx[w];
    }
    GpuLog('W', "%s #%lu heap %lu ctx %llx (vm %u fault va %llx; %lu of %lu chunk(s) x %lu KiB, target in flight %lu): "
           "%016llx %016llx %016llx %016llx %016llx %016llx %016llx %016llx", Tag, Nth, i,
           Pool->CtxVa + (ULONG64)i * Pool->CtxStride, Vm->Id, FaultVa, Heap->ChunkCount, Heap->MaxChunks, Heap->ChunkSize >> 10,
           Heap->TargetInFlight, W[0], W[1], W[2], W[3], W[4], W[5], W[6], W[7]);
    // 表头是最早分出的块：初始块挂表尾、依次链到下一块，增长出的块也挂表尾（RkgHeapAllocChunk），所以按表序写就是
    // 从旧到新。块头第一个字是 next 的编码（块地址 | 块大小 >> 12，jobseq.h 的 JsHeapChunkEncode），解开写在原文之前
    for (E = Heap->Chunks.Flink; E != &Heap->Chunks && Shown < Limit; E = E->Flink, Shown++) {
      RKG_HEAP_CHUNK   *Chunk = CONTAINING_RECORD(E, RKG_HEAP_CHUNK, Link);
      volatile ULONG64 *Hdr = (volatile ULONG64 *)Chunk->Kbo->Cpu;

      for (w = 0; w < RTL_NUMBER_OF(W); w++) {
        W[w] = Hdr[w];
      }
      GpuLog('W', "%s #%lu heap %lu chunk %lu seq %lu at %llx (vm %u): next %llx size %lu KiB; hdr %016llx %016llx %016llx "
             "%016llx %016llx %016llx %016llx %016llx", Tag, Nth, i, Shown, Chunk->Seq, Chunk->Kbo->GpuVa, Vm->Id,
             W[0] & ~0xFFFull, (ULONG)(W[0] & 0xFFFu) << 2, W[0], W[1], W[2], W[3], W[4], W[5], W[6], W[7]);
    }
    if (Heap->ChunkCount > Shown) {
      GpuLog('W', "%s #%lu heap %lu: %lu more chunk(s) not shown (at most %u per heap, vm %u)", Tag, Nth, i,
             Heap->ChunkCount - Shown, Limit, Vm->Id);
    }
  }
  RkgLockRelease(&Pool->Lock);
  if (Heaps == 0) {
    GpuLog('W', "%s #%lu heap: vm %u has a tiler heap pool without heaps (fault va %llx)", Tag, Nth, Vm->Id, FaultVa);
  }
  RkgHeapPoolPut(Pool);
}

// Polygon List 所在块的头尾（Parameters\PfHeapAll，增量渲染页错误的一次性探针）：看出错值来自刚交还的块还是写指针以外。
// 找块的办法同 RkgHeapPfFind，读法与锁同 RkgHeapPfLog：持池锁拷出头尾各 RKG_HEAP_PF_EDGE_BYTES 字节，放锁后写行。
_Use_decl_annotations_
ULONG
RkgHeapPfChunkEdges (RKG_VM *Vm, ULONG64 Va, ULONG Nth, ULONG Cs)
{
  RKG_HEAP_POOL *Pool;
  ULONG64        Head[RKG_HEAP_PF_EDGE_BYTES / sizeof(ULONG64)];
  ULONG64        Tail[RKG_HEAP_PF_EDGE_BYTES / sizeof(ULONG64)];
  ULONG64        Base = 0;
  ULONG          Size = 0;
  BOOLEAN        Found = FALSE;
  ULONG          Lines = 0;
  ULONG          i;
  ULONG          w;

  if (!NT_SUCCESS(RkgVmGetHeapPool(Vm, FALSE, &Pool))) {
    GpuLog('W', "pfdump #%lu cs%lu polygon list %llx: vm %u has no tiler heap pool", Nth, Cs, Va, Vm->Id);
    return 1u;
  }
  RkgLockAcquire(&Pool->Lock);
  for (i = 0; i < JS_HEAP_MAX_PER_POOL && !Found; i++) {
    RKG_HEAP   *Heap = Pool->Heaps[i];
    LIST_ENTRY *E;

    if (Heap == NULL || Heap->ChunkSize < RKG_HEAP_PF_EDGE_BYTES) {
      continue;
    }
    for (E = Heap->Chunks.Flink; E != &Heap->Chunks; E = E->Flink) {
      RKG_HEAP_CHUNK   *Chunk = CONTAINING_RECORD(E, RKG_HEAP_CHUNK, Link);
      volatile ULONG64 *Cpu = (volatile ULONG64 *)Chunk->Kbo->Cpu;
      ULONG             TailWord = (Heap->ChunkSize - RKG_HEAP_PF_EDGE_BYTES) / (ULONG)sizeof(ULONG64);

      if (Va < Chunk->Kbo->GpuVa || Va - Chunk->Kbo->GpuVa >= Heap->ChunkSize) {
        continue;
      }
      for (w = 0; w < RTL_NUMBER_OF(Head); w++) {
        Head[w] = Cpu[w];
        Tail[w] = Cpu[TailWord + w];
      }
      Base = Chunk->Kbo->GpuVa;
      Size = Heap->ChunkSize;
      Found = TRUE;
      break;
    }
  }
  RkgLockRelease(&Pool->Lock);
  RkgHeapPoolPut(Pool);
  if (!Found) {
    GpuLog('W', "pfdump #%lu cs%lu polygon list %llx: not in a tiler heap chunk of vm %u", Nth, Cs, Va, Vm->Id);
    return 1u;
  }
  for (w = 0; w < RTL_NUMBER_OF(Head); w += 8u) {
    GpuLog('W', "pfdump #%lu cs%lu polygon list %llx chunk %llx head +%lx: %016llx %016llx %016llx %016llx %016llx %016llx %016llx "
           "%016llx", Nth, Cs, Va, Base, w * 8u, Head[w], Head[w + 1], Head[w + 2], Head[w + 3], Head[w + 4], Head[w + 5],
           Head[w + 6], Head[w + 7]);
    Lines++;
  }
  for (w = 0; w < RTL_NUMBER_OF(Tail); w += 8u) {
    GpuLog('W', "pfdump #%lu cs%lu polygon list %llx chunk %llx tail +%lx: %016llx %016llx %016llx %016llx %016llx %016llx %016llx "
           "%016llx", Nth, Cs, Va, Base, Size - RKG_HEAP_PF_EDGE_BYTES + w * 8u, Tail[w], Tail[w + 1], Tail[w + 2], Tail[w + 3],
           Tail[w + 4], Tail[w + 5], Tail[w + 6], Tail[w + 7]);
    Lines++;
  }
  return Lines;
}
