// heap.h：tiler heap 池 RKG_HEAP_POOL 的布局与 heap.c 内部对象（B 路私有头，render.h 规则）。
// 文档：KMD-MEM-KBUF
// SPDX-License-Identifier: MIT
// Copyright 2023 Collabora ltd.
// Copyright (c) 2026 Meari
//
// 来源：Linux drivers/gpu/drm/panthor/panthor_heap.c（SPDX GPL-2.0 or MIT，按 MIT 使用）的 struct panthor_heap_chunk、
// struct panthor_heap、struct panthor_heap_pool，字段一一对应（ref/linux/panthor/panthor_heap.c:40-102）；改动见各字段注释。
// 跨模块只用 render.h 里 heap.c 的原型；本头只给 heap.c（与将来的 hosttest）用。
#pragma once

#include "render.h"
#include "jobseq.h"      // JS_HEAP_MAX_PER_POOL、JsHeap*（纯逻辑）

// panthor_heap_chunk
typedef struct _RKG_HEAP_CHUNK {
  LIST_ENTRY      Link;          // RKG_HEAP.Chunks（照 kbase 的 list_add_tail 尾插：表头 = 最早分配的那个，即首块）
  RKG_KBO        *Kbo;           // 所属 VM 内核区的内核 BO，NOEXEC；头 64 B {u64 next; u32 unknown[14]} 分块时写零（heap.c）
  ULONG           Seq;           // 所属池分出的第几个块（从 1 起）：只进诊断行，也是哨兵值里的块序号
} RKG_HEAP_CHUNK;

// panthor_heap（去掉 heap->lock：本移植的池锁是互斥锁，chunk 表的一切改动都在池锁内，见 heap.c 文件头）
typedef struct _RKG_HEAP {
  LIST_ENTRY      Chunks;        // RKG_HEAP_CHUNK.Link
  ULONG           ChunkSize;     // 4 KiB 对齐，128 KiB..8 MiB
  ULONG           MaxChunks;
  ULONG           TargetInFlight;// 未完成 render pass 超过它就不再分 chunk（让固件等片元作业）
  ULONG           ChunkCount;
  CSF_U32         RefusedLogged; // 已写过日志的被拒原因位（JS_HEAP_REFUSE_*）：每个原因每个 heap 只写一行
  ULONG           RefusedCount;  // 回复 0 的次数，销毁 heap 时写出
  ULONG64         LastRefusal;   // 上一次回复 0 的时刻（GpuNow100ns）；0 = 还没有回复过 0。只用于被拒日志里的间隔
} RKG_HEAP;

// panthor_heap_pool（每 VM 一个；render.h 里是不完整类型）
struct _RKG_HEAP_POOL {
  volatile LONG   Ref;           // kref：Vm->HeapPool 一个 + 每个 RkgVmGetHeapPool 的调用者一个
  PRKG_ENGINE     Eng;
  RKG_VM         *Vm;           // 弱（Lock）：池属于 VM，池活着 VM 就活着；NULL = 池已销毁（panthor 同）
  RKG_LOCK        Lock;          // panthor 的 rw_semaphore → 互斥（Heaps[]、各 heap 的 chunk 表、Vm）；KMUTEX
  RKG_KBO        *Ctx;           // gpu_contexts：ALIGN(128 × CtxStride, 4 KiB)，NOEXEC，缺省不共享（heap.c 差别 11）；销毁后 NULL
  ULONG64         CtxVa;         // = Ctx->GpuVa，创建时记下（增长/退回按 heap context 地址反算 id 用，不再解引用 Ctx）
  ULONG           CtxStride;     // panthor_heap_ctx_stride：ALIGN(32, L2 行大小)，本板 64
  RKG_HEAP       *Heaps[JS_HEAP_MAX_PER_POOL];   // xarray（XA_LIMIT(0, 127)，xa_alloc 取最小空位）
  volatile LONG   ChunkSeq;      // 本池已分出的块数（RKG_HEAP_CHUNK.Seq 的来源；初始块在池锁外分，所以用原子递增）
};
