// jobseq.c：作业指令序列、环回绕写入、tiler heap chunk 编码与增长判定的实现——纯逻辑，驱动与主机自测
// （test/hosttest_core.c）共用。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：KMD-SCH-RING-JSEQ
//
// 以下函数按原样写/改写自 Linux panthor（SPDX-License-Identifier: GPL-2.0 or MIT，按 MIT 使用）：
//   panthor_sched.c：Copyright 2023 Collabora ltd.
//     JsPrepare ← prepare_job_instrs()（profile_mask = 0 时实际发出的 11 条；FlushOp、FlushRepeat 取非缺省值的分支无参考，只供上板实验）；JsRingWrite ← copy_instrs_to_ringbuf()；
//     JsParamsFromCsif ← get_job_cs_params() 的寄存器与 waitall_mask；JsRingSizeValid ← group_create_queue() 的校验；
//     JsJobCoversExtract ← cs_slot_process_fault_event_locked() 的判定；JsHeapOomEval ← group_process_tiler_oom()。
//   panthor_heap.c：Copyright 2023 Collabora ltd.
//     JsHeapChunkEncode ← panthor_alloc_heap_chunk()/panthor_heap_grow() 的编码；JsHeapCtxStride ← panthor_heap_ctx_stride()；
//     JsHeapCheckCreate ← panthor_heap_create() 开头；JsHeapIdFromCtx/JsHeapGrowAllowed ← panthor_heap_grow()。
//   panthor_fw.h：Copyright 2023 Collabora ltd.  CS_FEATURES_WORK_REGS / CS_FEATURES_SCOREBOARDS。
//   mesa panvk（MIT）：JsFenceStore ← panvk_cmd_reset_queries() 写主机可见值的指令顺序，字段按 genxml/v10.xml。
#include "jobseq.h"

CSF_U32
JsCsFeaturesWorkRegs (CSF_U32 Features)
{
  return (Features & 0xFFu) + 1;                     // CS_FEATURES_WORK_REGS(x) (((x) & GENMASK(7, 0)) + 1)
}

CSF_U32
JsCsFeaturesScoreboards (CSF_U32 Features)
{
  return (Features >> 8) & 0xFFu;                    // CS_FEATURES_SCOREBOARDS(x) (((x) & GENMASK(15, 8)) >> 8)
}

int
JsParamsFromCsif (JS_PARAMS *P, CSF_U32 CsRegCount, CSF_U32 UnpreservedRegCount, CSF_U32 ScoreboardCount)
{
  // 序列用 rX:rX+1（48 位地址）与 rX+2:rX+3（MOV48 #1 写 64 位），都必须落在 unpreserved 区 [cs_reg − unpreserved, cs_reg)
  if (UnpreservedRegCount < 4 || UnpreservedRegCount > CsRegCount || ScoreboardCount == 0 || ScoreboardCount > 16) {
    return JS_E_INVAL;
  }
  P->AddrReg     = CsRegCount - UnpreservedRegCount; // params->addr_reg = cs_reg_count - unpreserved_cs_reg_count
  P->ValReg      = P->AddrReg + 2;                   // params->val_reg = params->addr_reg + 2
  P->WaitAllMask = (1u << ScoreboardCount) - 1;      // GENMASK(sched->sb_slot_count - 1, 0)
  P->FlushOp       = JS_FLUSH_OP_FULL;
  P->FlushRepeat   = 0;
  P->WaitSyncAddr  = 0;
  P->WaitSyncSeqno = 0;
  return JS_OK;
}

CSF_U32
JsFlushIdPick (CSF_U32 Mode, CSF_U32 UserId, int HwOn, int RegInWindow, CSF_U32 RegValue)
{
  if (UserId != 0) {
    return UserId;
  }
  if (Mode == JS_FLUSH_ID_EVERY_JOB || Mode == JS_FLUSH_ID_AT_PUSH) {
    return 0;
  }
  if (!HwOn || !RegInWindow) {
    return 0;
  }
  return ((RegValue & JS_FLUSH_ID_RESERVED_MASK) != 0) ? 0 : RegValue;
}

CSF_U32
JsPrepare (const JS_PARAMS *P, CSF_U64 Instrs[JS_INSTRS_PER_JOB])
{
  CSF_U32 n = 0;
  CSF_U32 i;
  int     HasWait = (P->WaitSyncAddr != 0 && P->WaitSyncSeqno != 0 && P->WaitSyncSeqno <= JS_VA_MASK + 1ull);

  if (HasWait) {
    // 先等片元子队列（CS 1）的内核同步对象到达目标序号再刷缓存：避免 FLUSH_CACHE2 失效其它缓存（L1 只读缓存）与
    // 在途片元作业重叠。编码按 genxml/v10.xml 的 CS MOVE48 / CS SYNC_WAIT64 与 cs_builder.h 的 cs_move64_to /
    // cs_sync64_wait：MOV48 零扩展到 64 位；SYNC_WAIT64 仅支持 LEQUAL(0) 与 GREATER(1)，条件 Greater 在位 [31:28]，
    // Error reject = 0，比较值取 WaitSyncSeqno − 1 即等价 *WaitSyncAddr ≥ WaitSyncSeqno。只用 unpreserved 的 AddrReg/ValReg（r92..r95）。
    /* MOV48 rX:rX+1, wait_sync_addr */
    Instrs[n++] = ((CSF_U64)JS_OP_MOV48 << 56) | (P->AddrReg << 48) | (P->WaitSyncAddr & JS_VA_MASK);
    /* MOV48 rX+2:rX+3, wait_sync_seqno - 1 */
    Instrs[n++] = ((CSF_U64)JS_OP_MOV48 << 56) | (P->ValReg << 48) | ((P->WaitSyncSeqno - 1ull) & JS_VA_MASK);
    /* SYNC_WAIT64.gt [rX:rX+1], rX+2:rX+3 */
    Instrs[n++] = ((CSF_U64)JS_OP_SYNC_WAIT64 << 56) | (P->AddrReg << 40) | (P->ValReg << 32) | (1ull << 28);
  }
  if (P->FlushRepeat != 0) {
    // 上板实验：连发若干次无条件的清理并失效。都延迟到记分板槽 0，下面的 WAIT(0) 等它们全部完成
    CSF_U32 MaxRep = HasWait ? (JS_FLUSH_REPEAT_MAX - JS_WAIT_SYNC_INSTRS) : JS_FLUSH_REPEAT_MAX;
    CSF_U32 Rep = (P->FlushRepeat > MaxRep) ? MaxRep : P->FlushRepeat;

    /* MOV32 rX+2, #0 */
    Instrs[n++] = (2ull << 56) | (P->ValReg << 48);
    for (i = 0; i < Rep; i++) {
      Instrs[n++] = (36ull << 56) | (0ull << 48) | (P->ValReg << 40) | (0 << 16) | 0x233;
    }
  } else {
    /* MOV32 rX+2, cs.latest_flush */
    Instrs[n++] = (2ull << 56) | (P->ValReg << 48) | P->LatestFlush;
    if (P->FlushOp == JS_FLUSH_OP_CLEAN) {
      /* FLUSH_CACHE2.l2_clean.lsc_clean.no_wait.signal(0) rX+2 */
      Instrs[n++] = (36ull << 56) | (0ull << 48) | (P->ValReg << 40) | (0 << 16) | 0x011;
    } else if (P->FlushOp == JS_FLUSH_OP_NO_OTHER) {
      /* FLUSH_CACHE2.l2_clean_inv.lsc_clean_inv.no_wait.signal(0) rX+2：上板实验，不失效其它缓存 */
      Instrs[n++] = (36ull << 56) | (0ull << 48) | (P->ValReg << 40) | (0 << 16) | 0x033;
    } else if (P->FlushOp != JS_FLUSH_OP_NONE) {
      /* FLUSH_CACHE2.clean_inv_all.no_wait.signal(0) rX+2 */
      Instrs[n++] = (36ull << 56) | (0ull << 48) | (P->ValReg << 40) | (0 << 16) | 0x233;
    }
  }
  /* MOV48 rX:rX+1, cs.start */
  Instrs[n++] = (1ull << 56) | (P->AddrReg << 48) | (P->CsStart & JS_VA_MASK);
  /* MOV32 rX+2, cs.size */
  Instrs[n++] = (2ull << 56) | (P->ValReg << 48) | (P->CsSize & 0xFFFFFFFFull);
  /* WAIT(0) => waits for FLUSH_CACHE2 instruction */
  Instrs[n++] = (3ull << 56) | (1 << 16);
  /* CALL rX:rX+1, rX+2 */
  Instrs[n++] = (32ull << 56) | (P->AddrReg << 40) | (P->ValReg << 32);
  /* MOV48 rX:rX+1, sync_addr */
  Instrs[n++] = (1ull << 56) | (P->AddrReg << 48) | (P->SyncAddr & JS_VA_MASK);
  /* MOV48 rX+2, #1 */
  Instrs[n++] = (1ull << 56) | (P->ValReg << 48) | 1;
  /* WAIT(all) */
  Instrs[n++] = (3ull << 56) | ((CSF_U64)P->WaitAllMask << 16);
  /* SYNC_ADD64.system_scope.propage_err.nowait rX:rX+1, rX+2 */
  Instrs[n++] = (51ull << 56) | (0ull << 48) | (P->AddrReg << 40) | (P->ValReg << 32) | (0 << 16) | 1;
  /* ERROR_BARRIER：这样可以在 job 边界从故障中恢复。 */
  Instrs[n++] = (47ull << 56);

  // 需要按缓存行对齐以满足预取器：补 0 到 8 条的整数倍
  for (i = n; i < JS_INSTRS_PER_JOB; i++) {
    Instrs[i] = 0;
  }
  return (n + JS_INSTRS_PER_LINE - 1) & ~(JS_INSTRS_PER_LINE - 1);
}

// 指令字段按 mesa 的 genxml：MOVE48、MOVE32、WAIT、STORE_MULTIPLE（Offset 0..15、Mask 16..31、Address 40..47、
// Base register 48..55）、FLUSH_CACHE2（L2 0..3、LSC 4..7、Other 8..11、Wait mask 16..31、Latest Flush ID 40..47、
// Signal slot 48..51）[参考: mesa/src/mesa-26.0.8/src/panfrost/genxml/v10.xml:561-577、671-677、725-733]。
// 顺序照 panvk 写主机可见值的做法：存 → 等写存 → FLUSH_CACHE2 CLEAN/CLEAN、刷新号 0 → 等刷新
// [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/csf/panvk_vX_cmd_query.c:135-150]。刷新号取 0：panvk 这一处的
// 刷新号寄存器是同一段里清零的暂存寄存器（同文件 :124-128），要的是无条件刷新 [推断]。写之前先等此前的任务、先清一次缓存，是 panthor 在写同步对象之前的 WAIT(all)
// [参考: ref/linux/panthor/panthor_sched.c:3260-3268]，再加上"值不能先于拷贝结果到内存"。
// 不用 SYNC_SET64：它在 Address + 8 写错误状态 [参考: mesa/src/mesa-26.0.8/src/panfrost/genxml/v10.xml:836-845]。
CSF_U32
JsFenceStore (const JS_PARAMS *P, CSF_U64 GpuVa, CSF_U64 Value, CSF_U64 Instrs[JS_FENCE_INSTRS])
{
  const CSF_U64 Flush = (36ull << 56) | (0ull << 48) | (P->ValReg << 40) | (0ull << 16) | (0ull << 8) | (1ull << 4) | 1ull;
  const CSF_U64 WaitAll = (3ull << 56) | ((CSF_U64)P->WaitAllMask << 16);
  CSF_U32       n = 0;

  if (GpuVa == 0 || (GpuVa & 7u) != 0 || GpuVa > 0xFFFFFFFFFFF8ull) {
    return 0;
  }
  /* WAIT(all)：此前的任务（拷贝）全部完成 */
  Instrs[n++] = WaitAll;
  /* MOV32 rX+2, #0：刷新号 0 */
  Instrs[n++] = (2ull << 56) | (P->ValReg << 48);
  /* FLUSH_CACHE2.l2_clean.lsc_clean.signal(0) rX+2：拷贝结果写回内存 */
  Instrs[n++] = Flush;
  Instrs[n++] = WaitAll;
  /* MOV48 rX:rX+1, GpuVa */
  Instrs[n++] = (1ull << 56) | (P->AddrReg << 48) | GpuVa;
  /* MOV32 rX+2, 低 32 位；MOV32 rX+3, 高 32 位（MOV48 只装 48 位，值可以到 UINT64_MAX） */
  Instrs[n++] = (2ull << 56) | (P->ValReg << 48) | (Value & 0xFFFFFFFFull);
  Instrs[n++] = (2ull << 56) | ((P->ValReg + 1) << 48) | (Value >> 32);
  /* STORE_MULTIPLE rX+2:rX+3 → [rX:rX+1 + 0]，掩码 0x3 = 两个 32 位寄存器 */
  Instrs[n++] = (21ull << 56) | (P->ValReg << 48) | (P->AddrReg << 40) | (0x3ull << 16);
  Instrs[n++] = WaitAll;
  /* 再清一次：写进的值到内存，系统读 CPU 映射时看得到 */
  Instrs[n++] = (2ull << 56) | (P->ValReg << 48);
  Instrs[n++] = Flush;
  Instrs[n++] = WaitAll;
  return n;
}

int
JsStreamRangeOk (CSF_U64 Addr, CSF_U64 Size)
{
  return Addr <= JS_VA_MASK && Size <= (JS_VA_MASK + 1u) - Addr;
}

int
JsRingSizeValid (CSF_U64 RingSize)
{
  // if (args->ringbuf_size < SZ_4K || args->ringbuf_size > SZ_64K || !is_power_of_2(args->ringbuf_size)) return -EINVAL;
  return RingSize >= JS_RING_MIN_SIZE && RingSize <= JS_RING_MAX_SIZE && (RingSize & (RingSize - 1)) == 0;
}

CSF_U64
JsRingSpace (CSF_U64 RingSize, CSF_U64 Insert, CSF_U64 Extract)
{
  CSF_U64 Used;

  if (Extract > Insert) {
    return 0;
  }
  Used = Insert - Extract;
  return (Used > RingSize) ? 0 : RingSize - Used;
}

CSF_U64
JsRingWrite (volatile CSF_U64 *Ring, CSF_U64 RingSize, CSF_U64 Insert, const CSF_U64 *Instrs, CSF_U32 Count)
{
  // copy_instrs_to_ringbuf：start = insert & (size − 1)；written = min(size − start, bytes)；剩下的从环头写
  CSF_U64 Start = (Insert & (RingSize - 1)) / sizeof(CSF_U64);
  CSF_U64 Slots = RingSize / sizeof(CSF_U64);
  CSF_U32 i;

  for (i = 0; i < Count; i++) {
    Ring[(Start + i) % Slots] = Instrs[i];
  }
  return Insert + (CSF_U64)Count * sizeof(CSF_U64);
}

int
JsJobCoversExtract (CSF_U64 RingStart, CSF_U64 RingEnd, CSF_U64 Extract)
{
  // if (cs_extract >= job->ringbuf.end) continue; if (cs_extract < job->ringbuf.start) break; → 这一个带错
  return Extract >= RingStart && Extract < RingEnd;
}

int
JsJobDone (CSF_U64 SyncSeqno, CSF_U64 JobSeqno)
{
  return SyncSeqno >= JobSeqno;                      // queue_check_job_completion：syncobj->seqno < job->done_fence->seqno 时停
}

void
JsSyncobjSlotReset (volatile CSF_U64 *Page, CSF_U32 Index)
{
  volatile CSF_U64 *Slot = Page + (CSF_U64)Index * (JS_SYNCOBJ_STRIDE / sizeof(CSF_U64));

  Slot[0] = 0;                                       // seqno
  Slot[1] = 0;                                       // status 与填充
}

CSF_U64
JsHeapChunkEncode (CSF_U64 ChunkVa, CSF_U32 ChunkSize)
{
  return (ChunkVa & ~0xFFFull) | (ChunkSize >> 12);  // (gpuva & GENMASK_ULL(63, 12)) | (heap->chunk_size >> 12)
}

CSF_U32
JsHeapCtxStride (CSF_U32 L2Features)
{
  // ALIGN(HEAP_CONTEXT_SIZE, GPU_L2_FEATURES_LINE_SIZE(l2_features))，LINE_SIZE(x) = 1 << ((x) & GENMASK(7, 0))
  CSF_U32 Line = 1u << (L2Features & 0xFFu & 31u);

  return (JS_HEAP_CONTEXT_SIZE + Line - 1) & ~(Line - 1);
}

int
JsHeapCheckCreate (CSF_U32 InitialChunks, CSF_U32 ChunkSize, CSF_U32 MaxChunks)
{
  if (InitialChunks == 0 || InitialChunks > MaxChunks) {
    return JS_E_INVAL;
  }
  if ((ChunkSize & 0xFFFu) != 0 || ChunkSize < JS_HEAP_CHUNK_MIN || ChunkSize > JS_HEAP_CHUNK_MAX) {
    return JS_E_INVAL;                               // !IS_ALIGNED(chunk_size, PAGE_SIZE) || < SZ_128K || > SZ_8M
  }
  return JS_OK;
}

int
JsHeapIdFromCtx (CSF_U64 CtxVa, CSF_U64 PoolVa, CSF_U32 Stride, CSF_U32 *HeapId)
{
  CSF_U64 Offset = CtxVa - PoolVa;                   // u64 offset = heap_gpu_va - panthor_kernel_bo_gpuva(pool->gpu_contexts)
  CSF_U32 Id;

  *HeapId = 0;
  if (Stride == 0) {
    return JS_E_INVAL;
  }
  Id = (CSF_U32)Offset / Stride;                     // u32 heap_id = (u32)offset / panthor_heap_ctx_stride(ptdev)
  if (Offset > 0xFFFFFFFFull || Id >= JS_HEAP_MAX_PER_POOL) {
    return JS_E_INVAL;
  }
  *HeapId = Id;
  return JS_OK;
}

int
JsHeapOomEval (CSF_U32 VtStart, CSF_U32 VtEnd, CSF_U32 FragEnd, CSF_U32 *InFlight, CSF_U32 *Pending)
{
  if (FragEnd > VtEnd || VtEnd >= VtStart) {
    *InFlight = 1;                                   // frag_end_err：renderpasses_in_flight = 1
    *Pending  = 1;                                   // pending_frag_count = 1
    return JS_E_INVAL;
  }
  *InFlight = VtStart - FragEnd;                     // renderpasses_in_flight = vt_start - frag_end
  *Pending  = VtEnd - FragEnd;                       // pending_frag_count = vt_end - frag_end
  return JS_OK;
}

CSF_U32
JsHeapGrowRefusal (CSF_U32 InFlight, CSF_U32 TargetInFlight, CSF_U32 ChunkCount, CSF_U32 MaxChunks)
{
  CSF_U32 Reason = JS_HEAP_REFUSE_NONE;

  if (ChunkCount >= MaxChunks) {
    Reason |= JS_HEAP_REFUSE_MAX;
  }
  if (InFlight > TargetInFlight) {
    Reason |= JS_HEAP_REFUSE_INFLIGHT;
  }
  return Reason;
}

int
JsHeapGrowAllowed (CSF_U32 InFlight, CSF_U32 TargetInFlight, CSF_U32 ChunkCount, CSF_U32 MaxChunks)
{
  return (JsHeapGrowRefusal(InFlight, TargetInFlight, ChunkCount, MaxChunks) != JS_HEAP_REFUSE_NONE) ? JS_E_NOMEM : JS_OK;
}

int
JsHeapRefusalFirst (CSF_U32 *Logged, CSF_U32 Reason)
{
  if ((Reason & ~*Logged) == 0) {
    return 0;
  }
  *Logged |= Reason;
  return 1;
}

// 见 jobseq.h：JobFlushCleanMask 选出的子队列不失效其它缓存（FULL 改为 NO_OTHER），其余照 Op（Op 的合法性由 JsPrepare
// 照旧处理）
CSF_U32
JsFlushOpForQueue (CSF_U32 Op, CSF_U32 CleanMask, CSF_U32 QueueIndex)
{
  if (QueueIndex < 32u && ((CleanMask >> QueueIndex) & 1u) != 0 && Op == JS_FLUSH_OP_FULL) {
    return JS_FLUSH_OP_NO_OTHER;
  }
  return Op;
}

int
JsFlushWaitFragForQueue (CSF_U32 Op, CSF_U32 CleanMask, CSF_U32 QueueIndex)
{
  if (QueueIndex >= JS_WAIT_FRAG_MAX_QUEUES || QueueIndex == JS_FRAG_QUEUE_INDEX) {
    return 0;
  }
  if (((CleanMask >> (JS_FLUSH_WAIT_FRAG_SHIFT + QueueIndex)) & 1u) == 0) {
    return 0;
  }
  return (JsFlushOpForQueue(Op, CleanMask, QueueIndex) == JS_FLUSH_OP_FULL) ? 1 : 0;
}

void
JsPlanSubmitFragWait (const CSF_U32 *QueueIdx, const CSF_U32 *NonEmpty, CSF_U32 Count, CSF_U32 Op, CSF_U32 CleanMask,
                      CSF_U64 *FragEnqueuedSeqno, JS_SUBMIT_WAIT_ITEM *Out)
{
  CSF_U32 w = 0;

  if (QueueIdx == CSF_NULL || NonEmpty == CSF_NULL || FragEnqueuedSeqno == CSF_NULL || Out == CSF_NULL || Count == 0u) {
    return;
  }
  while (w < Count) {
    CSF_U32 e = w + 1u;
    CSF_U32 k;
    CSF_U64 WaveFragSeq = *FragEnqueuedSeqno;
    int     WaveHasWaitCs0 = 0;

    // 同一波次内子队列号严格递增（0 → 1 → 2）；不递增时说明进入了同一包里的下一条命令缓冲或下一段。
    while (e < Count && QueueIdx[e] > QueueIdx[e - 1u]) {
      e++;
    }
    for (k = w; k < e; k++) {
      if (NonEmpty[k] != 0u && QueueIdx[k] == 0u && JsFlushWaitFragForQueue(Op, CleanMask, 0u) != 0) {
        WaveHasWaitCs0 = 1;
        break;
      }
    }
    for (k = w; k < e; k++) {
      Out[k].WaitFragSeqno = 0;
      Out[k].ForceFlush    = 0;
      Out[k].Reserved      = 0;
      if (NonEmpty[k] == 0u) {
        continue;
      }
      if (QueueIdx[k] == JS_FRAG_QUEUE_INDEX) {
        (*FragEnqueuedSeqno)++;
      } else if (WaveFragSeq != 0 && JsFlushWaitFragForQueue(Op, CleanMask, QueueIdx[k]) != 0) {
        Out[k].WaitFragSeqno = WaveFragSeq;
        Out[k].ForceFlush    = (QueueIdx[k] == 0u || !WaveHasWaitCs0) ? 1u : 0u;
      }
    }
    w = e;
  }
}
