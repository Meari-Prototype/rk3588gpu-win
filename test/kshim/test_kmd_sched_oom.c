// test_kmd_sched_oom.c：test_kmd_sched 的 tiler OOM 用例：回复前后的挂起暂缓与 kbase 两种情形，命令流转储的
//   平铺器上下文与片元快照环（第 8、8b 节）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：TST-HOST-KMD
#include "test_kmd_sched.h"

// ---- tiler OOM 回复前后的挂起暂缓（suspack.h 的同名一节；group.c 的 RkgGroupProcessTilerOom、RkgCsgSuspendRequestLocked、
// RkgSchedSuspendPollLocked） ----------------------------------------------------------------------------------------------
// 开发板实测：三组缩小的 tiler 堆，九层强制增量渲染的批到上限时，固件报的堆上下文是 0x211000，游标 vt_start 28、vt_end 27、
// frag_end 27，事件位 req 00000501 ack 04000001；驱动回 0 块（INSUFFICIENT_RESOURCES 0xc000009a）。之后系统的抢占让驱动对这
// 个组发 SUSPEND（发起方 08）：发出时刻 = 挂起确认的日志时刻 − 确认时长，相对回 0 块的日志时刻，出事的两次是 379 µs（x64，
// 2048 KiB、上限 2）与 116 µs（x86，256 KiB、上限 8），恢复后组再没有任何 CS 事件；没出事的两次是 1035 µs（ARM64，2048 KiB、
// 上限 2）与 2476 µs（x64，256 KiB、上限 2）。用例按暂缓规则走一遍：回 0 块、固件确认门铃、按实测间隔来抢占，挂起要暂缓到
// 固件再报 TILER_OOM，发出后这次 OOM 不回复。不暂缓时 SUSPEND 在请求时当场写出，"held" 一条失败。
typedef struct {
  const char *Name;
  ULONG       VmId;          // 堆日志里的 vm 号
  ULONG       ChunkKiB;
  ULONG       MaxChunks;
  ULONG       SuspendUs;     // 回 0 块到发 SUSPEND 的间隔
  BOOLEAN     BoardHang;     // 开发板上这一次恢复后再无进展
} OOM_BOARD_CASE;

static const OOM_BOARD_CASE g_OomBoard[] = {
  { "c2m-max2-x64", 31u, 2048u, 2u, 379u, TRUE },
  { "c256k-max8-x86", 29u, 256u, 8u, 116u, TRUE },
  { "c2m-max2-arm64", 30u, 2048u, 2u, 1035u, FALSE },
  { "c256k-max2-x64", 25u, 256u, 2u, 2476u, FALSE },
};

// 组在哪个槽、组号，以及固件报 TILER_OOM 时 CS 输出页上的游标与事件位（报之前的 req 与 ack；报时翻 ack 的 TILER_OOM 位）
typedef struct {
  ULONG Slot;
  ULONG Handle;
  ULONG VtStart, VtEnd, FragEnd;
  ULONG CsReq, CsAck;
} OOM_SITE;

// 开发板实测（缩小 tiler 堆第一次上板，x64 那次）：组 4193 在 CSG 1，vt_start 28、vt_end 27、frag_end 27，回复之前
// req 00000501 ack 04000001
static const OOM_SITE g_OomSiteShrink = { 1u, 4193u, 28u, 27u, 27u, 0x00000501u, 0x00000001u };

#define OOM_HEAP_CTX    0x211000ull  // 开发板实测：堆上下文地址
#define OOM_MAX_CHUNKS  8u

// 一个在槽的组、一条队列、一个到了上限的堆。组的外壳与 group.c 的 RKG_GROUP_X 同布局（组、队列数组、TilerOom 位）。
typedef struct {
  PGPU_DEVICE     Dev;
  PRKG_ENGINE     Eng;
  ULONG           Slot;
  CSF_GLB_INPUT   GlbIn;
  CSF_GLB_OUTPUT  GlbOut;
  CSF_CSG_INPUT   CsgIn;
  CSF_CSG_OUTPUT  CsgOut;
  CSF_CS_INPUT    CsIn;
  CSF_CS_OUTPUT   CsOut;
  struct {
    RKG_GROUP Group;
    RKG_QUEUE Queues[RKG_MAX_CS_PER_CSG];
    ULONG     TilerOom;
  } G;
  RKG_VM          Vm;
  RKG_PROCESS     Proc;
  RKG_HEAP_POOL   Pool;
  RKG_HEAP        Heap;
  RKG_HEAP_CHUNK  Chunk[OOM_MAX_CHUNKS];
  RKG_KBO         ChunkKbo[OOM_MAX_CHUNKS];
  ULONG64         ChunkHdr[OOM_MAX_CHUNKS][8];
  RKG_KBO         CtxKbo;
  ULONG64         CtxMem[JS_HEAP_MAX_PER_POOL * 8];
  RKG_KBO         IfaceKbo;
  UCHAR           IfaceMem[CSF_QUEUE_IFACE_SIZE];
  ULONG           Doorbells;     // 全局门铃寄存器（doorbell 0）被写的次数
  BOOLEAN         FwTakesDoorbell;   // TRUE：固件在门铃寄存器被写时当场处理 CSG 的 CS 门铃（DOORBELL_ACK 跟上 DOORBELL_REQ）
} OOM_FIX;

static OOM_FIX g_Oom;

static BOOLEAN OomDoorbell(PVOID Context, ULONG64 Pa, ULONG Width, ULONG64 Value)
{
  UNREFERENCED_PARAMETER(Context);
  UNREFERENCED_PARAMETER(Width);
  UNREFERENCED_PARAMETER(Value);
  if (Pa == GPU_MMIO_PHYS + CSF_DOORBELL(CSF_GLB_DOORBELL_ID)) {
    g_Oom.Doorbells++;
    if (g_Oom.FwTakesDoorbell) {
      g_Oom.CsgOut.DoorbellAck = g_Oom.CsgIn.DoorbellReq;
    }
  }
  return FALSE;
}

static OOM_FIX *OomSetup(const OOM_BOARD_CASE *C, const OOM_SITE *Site, ULONG TestUs)
{
  OOM_FIX   *F = &g_Oom;
  RKG_GROUP *G;
  RKG_QUEUE *Q;
  ULONG      i;

  RtlZeroMemory(F, sizeof(*F));
  RkgHostT501SnapReset();                            // 崩溃现场探针的行数预算按设备启动重来（板上由 StartDevice 清）
  F->Dev = SchedDevAdd();
  F->Eng = RkgEng(F->Dev);
  F->Slot = Site->Slot;
  EngineReady(F->Eng);
  F->Eng->OomSuspendTestUs = TestUs;
  F->Dev->Regs = kshim_mmio_add("gpu", GPU_MMIO_PHYS, GPU_MMIO_SIZE, NULL, OomDoorbell, F->Dev);
  F->Dev->HwOn = TRUE;
  F->Dev->Fw.IfaceReady = TRUE;
  F->Dev->Fw.GlbIn = &F->GlbIn;
  F->Dev->Fw.GlbOut = &F->GlbOut;

  // 进程的预留区全部链接（挂起门放行）
  F->Proc.Magic = RKG_PROCESS_MAGIC;
  F->Proc.LeafCount = RKG_RESV_LEAVES;
  F->Proc.ResvSize = RKG_RESV_SIZE;
  for (i = 0; i < RKG_RESV_MASK_WORDS; i++) {
    F->Proc.LinkedMask[i] = -1;
  }
  F->Vm.Eng = F->Eng;
  F->Vm.Id = C->VmId;
  F->Vm.Process = &F->Proc;
  F->Vm.HeapPool = &F->Pool;
  RkgLockInit(&F->Vm.HeapLock);

  // 堆：到了上限，块按分配次序挂在表里，表头是最早分配的块（开发板实测 2048 KiB 的两块是 0x400000、0x600000）
  F->Pool.Ref = 1;
  F->Pool.Eng = F->Eng;
  F->Pool.Vm = &F->Vm;
  RkgLockInit(&F->Pool.Lock);
  F->CtxKbo.Cpu = (volatile UCHAR *)F->CtxMem;
  F->CtxKbo.GpuVa = OOM_HEAP_CTX;
  F->CtxKbo.Size = sizeof(F->CtxMem);
  F->Pool.Ctx = &F->CtxKbo;
  F->Pool.CtxVa = OOM_HEAP_CTX;
  F->Pool.CtxStride = 64u;
  F->Pool.Heaps[0] = &F->Heap;
  InitializeListHead(&F->Heap.Chunks);
  F->Heap.ChunkSize = C->ChunkKiB * 1024u;
  F->Heap.MaxChunks = C->MaxChunks;
  F->Heap.TargetInFlight = 65535u;
  for (i = 0; i < C->MaxChunks; i++) {
    F->ChunkKbo[i].Cpu = (volatile UCHAR *)F->ChunkHdr[i];
    F->ChunkKbo[i].GpuVa = 0x400000ull + (ULONG64)i * F->Heap.ChunkSize;
    F->ChunkKbo[i].Size = F->Heap.ChunkSize;
    F->Chunk[i].Kbo = &F->ChunkKbo[i];
    F->Chunk[i].Seq = i + 1u;
    InsertTailList(&F->Heap.Chunks, &F->Chunk[i].Link);
    F->Heap.ChunkCount++;
  }

  // 组与队列：在 Site->Slot 上、ACTIVE，CSG 状态 RESUME 已确认，CS 0 有一个在飞作业（环的取出点 0x80）
  G = &F->G.Group;
  Q = &F->G.Queues[0];
  G->Eng = F->Eng;
  G->Vm = &F->Vm;
  G->Wddm = TRUE;
  G->Handle = Site->Handle;
  G->Ref = 2;
  G->Slot = (LONG)F->Slot;
  G->State = RKG_GROUP_ACTIVE;
  G->QueueCount = 1;
  G->Queues[0] = Q;
  InitializeListHead(&G->HeldList);
  Q->Group = G;
  InitializeListHead(&Q->Pending);
  InitializeListHead(&Q->InFlight);
  F->IfaceKbo.Cpu = F->IfaceMem;
  F->IfaceKbo.Size = sizeof(F->IfaceMem);
  Q->Iface = &F->IfaceKbo;
  ((CSF_RINGBUF_OUTPUT *)(F->IfaceMem + CSF_RINGBUF_OUTPUT_OFFSET))->Extract = 0x80u;
  F->Eng->CsgSlotCount = 8;
  F->Eng->CsSlotCount = 1;
  F->Eng->Slots[F->Slot].Group = G;
  F->Eng->Slots[F->Slot].In = &F->CsgIn;
  F->Eng->Slots[F->Slot].Out = &F->CsgOut;
  F->Eng->Slots[F->Slot].CsIn[0] = &F->CsIn;
  F->Eng->Slots[F->Slot].CsOut[0] = &F->CsOut;
  F->CsgIn.Req = CSF_CSG_STATE_RESUME;
  F->CsgOut.Ack = CSF_CSG_STATE_RESUME;
  F->CsIn.Req = Site->CsReq;
  F->CsOut.Ack = Site->CsAck;
  F->CsOut.HeapAddress = OOM_HEAP_CTX;
  F->CsOut.HeapVtStart = Site->VtStart;
  F->CsOut.HeapVtEnd = Site->VtEnd;
  F->CsOut.HeapFragEnd = Site->FragEnd;
  return F;
}

// 固件报一次 TILER_OOM：翻 CS 的 ack 事件位与 CSG 的 cs_irq 提示位，再走调度线程的事件轮（RkgSchedProcessEventsLocked）：
// 驱动记下待处理位，照 panthor 当场翻这个 CS 的门铃请求位并敲门铃，TILER_OOM 本身要等回复才应答
static VOID OomRaise(OOM_FIX *F)
{
  F->CsOut.Ack ^= CSF_CS_TILER_OOM;
  F->CsgOut.CsIrqReq ^= 1u;
  RkgHwGateShared(F->Eng);
  RkgLockAcquire(&F->Eng->SchedLock);
  RkgSchedProcessEventsLocked(F->Eng);
  RkgLockRelease(&F->Eng->SchedLock);
  RkgHwGateRelease(F->Eng);
}

static BOOLEAN OomEventPending(const OOM_FIX *F)
{
  return (BOOLEAN)(((F->CsIn.Req ^ F->CsOut.Ack) & CSF_CS_TILER_OOM) != 0);
}

static BOOLEAN OomSuspendWritten(const OOM_FIX *F)
{
  return (BOOLEAN)((F->CsgIn.Req & CSF_CSG_STATE_MASK) == CSF_CSG_STATE_SUSPEND);
}

static BOOLEAN OomRequest(OOM_FIX *F, ULONG Origin)
{
  BOOLEAN Written;

  RkgHwGateShared(F->Eng);
  RkgLockAcquire(&F->Eng->SchedLock);
  Written = RkgCsgSuspendRequestLocked(F->Eng, F->Slot, Origin, TRUE);
  RkgLockRelease(&F->Eng->SchedLock);
  RkgHwGateRelease(F->Eng);
  return Written;
}

static VOID OomPoll(OOM_FIX *F)
{
  RkgHwGateShared(F->Eng);
  RkgLockAcquire(&F->Eng->SchedLock);
  (VOID)RkgSchedSuspendPollLocked(F->Eng, NULL);
  RkgLockRelease(&F->Eng->SchedLock);
  RkgHwGateRelease(F->Eng);
}

static VOID OomTeardown(OOM_FIX *F)
{
  RtlZeroMemory(&F->Eng->Slots[F->Slot], sizeof(F->Eng->Slots[F->Slot]));
  F->Eng->PreemptSuspWaits = 0;
  F->Dev->Fw.IfaceReady = FALSE;
  F->Dev->Fw.GlbIn = NULL;
  F->Dev->Fw.GlbOut = NULL;
  F->Dev->HwOn = FALSE;
  F->Dev->Regs = NULL;
  KmdDevRemove(F->Dev);
}

// 环里的作业完成：取出点从 0x80 走到 0x100
static VOID OomJobDone(OOM_FIX *F)
{
  ((CSF_RINGBUF_OUTPUT *)(F->IfaceMem + CSF_RINGBUF_OUTPUT_OFFSET))->Extract = 0x100u;
}

// 回 0 块：堆到上限的日志与回复的内容，供各用例共用
static VOID OomReplyNoChunk(OOM_FIX *F, const OOM_BOARD_CASE *C)
{
  char  Want[160];
  ULONG Mark = KmdLogMark();
  ULONG Rings;

  OomRaise(F);
  Rings = F->Doorbells;
  RkgSchedTilerOom(F->Eng);
  (VOID)_snprintf_s(Want, sizeof(Want), _TRUNCATE, "not grown (chunk limit reached): %lu of %lu chunks, 1 render pass(es) in "
                    "flight (target 65535), 0 fragment job(s) pending", C->MaxChunks, C->MaxChunks);
  KCHECK(KmdLogFind(Mark, Want) != NULL || F->Heap.RefusedCount > 1u,
    "%s: the heap at its limit refuses to grow, the first refusal is logged with the board state ('%s')", C->Name, Want);
  KCHECK(!OomEventPending(F) && F->CsIn.HeapStart == 0 && F->CsIn.HeapEnd == 0 &&
         ((F->CsgIn.DoorbellReq ^ F->CsgOut.DoorbellAck) & 1u) != 0 && F->Doorbells == Rings + 1u &&
         KmdLogFind(Mark, "vt_start 28 vt_end 27 frag_end 27 (in flight 1, pending fragment 0) -> reply chunk 0 (0xc000009a)") != NULL,
    "%s: TILER_OOM replied with no chunk: event pending %lu, heap_start %llx, CS doorbell request pending %lu, doorbell 0 rung %lu time(s) by the reply",
    C->Name, (ULONG)OomEventPending(F), F->CsIn.HeapStart, (ULONG)((F->CsgIn.DoorbellReq ^ F->CsgOut.DoorbellAck) & 1u),
    F->Doorbells - Rings);
  KCHECK(F->G.Queues[0].OomReplyAt != 0 && F->G.Queues[0].OomReplyNull && F->G.Queues[0].OomReplyExtract == 0x80u,
    "%s: the queue records the reply: at %llu, no chunk %lu, extract %llx (want 0x80)", C->Name, F->G.Queues[0].OomReplyAt,
    (ULONG)F->G.Queues[0].OomReplyNull, F->G.Queues[0].OomReplyExtract);
  KCHECK(F->Eng->Slots[F->Slot].Susp.Origin == 0 && KmdLogFind(Mark, "oom suspend test #") == NULL,
    "%s: OomSuspendTestUs 0 (the default): no diagnostic SUSPEND after the no-chunk reply (origin %02lx)", C->Name,
    F->Eng->Slots[F->Slot].Susp.Origin);
}

static VOID OomTakeDoorbell(OOM_FIX *F)
{
  F->CsgOut.DoorbellAck = F->CsgIn.DoorbellReq;      // 固件处理了这次 CS 门铃
}

// ---- 回归：诊断注入开关 200 µs，按开发板实测的暂缓行原样回放 ----
// 开发板实测（ARM64，2048 KiB、上限 2，fl11probe -opt -only opt_rtidx_ir，OomSuspendTestUs = 200；暂缓按本驱动的规则时
// 探针 RESULT pass=3 fail=0，不暂缓或只等门铃时设备被移除 0x887a0006、ResetEngine 2 行）：
//   第 1 次：堆上下文 211000，vm 10 的堆 "2 of 2 chunks, 1 render pass(es) in flight (target 65535), 0 fragment job(s)
//   pending"，vt_start 2 vt_end 1 frag_end 1，回复时 req 04000501 ack 00000001，回 0 块；200 µs 后组 4105 CSG 7 的
//   挂起（发起方 80）暂缓，暂缓行原因只有增量渲染（门铃已被固件取走）；1233 µs 后以 "TILER_OOM pending 0, job progress 1,
//   doorbell pending 0" 发出。
//   第 2 次：vt_start 5 vt_end 4 frag_end 4，回复时 req 00000501 ack 04000001；暂缓 1099 µs 后固件再报 TILER_OOM，以
//   "TILER_OOM pending 1, job progress 0, doorbell pending 1" 发出，这次 TILER_OOM 不回复（第 1 次不回复）。
// 行尾的序号（hold #、released #、test #、不回复的 #）是 group.c 里整个进程共用的计数：本用例要在其余 tiler OOM 用例之前
// 运行，序号才与开发板的第 1、2 次相同（main 里的次序）。
static const OOM_BOARD_CASE g_OomIrSusp = { "ir-susp-c2m-max2-arm64", 10u, 2048u, 2u, 200u, FALSE };
static const OOM_SITE g_OomIrSuspSite1 = { 7u, 4105u, 2u, 1u, 1u, 0x04000501u, 0x04000001u };
static const OOM_SITE g_OomIrSuspSite2 = { 7u, 4105u, 5u, 4u, 4u, 0x00000501u, 0x00000001u };

VOID TestOomIrSuspBoard(VOID)
{
  const OOM_BOARD_CASE *C = &g_OomIrSusp;
  RKG_CSG_SUSP         *S;
  OOM_FIX              *F;
  ULONG                 Mark, Refused;

  KmdCaseBegin("oom-hold-ir-susp-arm64-1");
  F = OomSetup(C, &g_OomIrSuspSite1, 200u);
  S = &F->Eng->Slots[F->Slot].Susp;
  F->FwTakesDoorbell = TRUE;                         // 开发板：暂缓行里没有门铃一项，200 µs 之内固件已取走回复的门铃
  Mark = KmdLogMark();
  OomRaise(F);
  RkgSchedTilerOom(F->Eng);
  KCHECK(KmdLogFind(Mark, "heap: vm 10 heap 0 not grown (chunk limit reached): 2 of 2 chunks, 1 render pass(es) in flight "
                          "(target 65535), 0 fragment job(s) pending") != NULL &&
         KmdLogFind(Mark, "sched: TILER_OOM group 4105 CSG 7 CS 0: heap 211000 vt_start 2 vt_end 1 frag_end 1 (in flight 1, "
                          "pending fragment 0) -> reply chunk 0 (0xc000009a); event pending when replied (req 04000501 ack 00000001)") != NULL &&
         !OomEventPending(F) && F->G.Queues[0].OomReplyNull,
    "board hold #1: the heap at 2 of 2 chunks refuses and TILER_OOM is answered with no chunk (event pending %lu)",
    (ULONG)OomEventPending(F));
  KCHECK(KmdLogFind(Mark, "sched: group 4105 CSG 7 SUSPEND (origin 80) held: queue 0, incremental rendering after its no-chunk "
                          "TILER_OOM reply is still running (hold #1)") != NULL &&
         KmdLogFind(Mark, "sched: oom suspend test #1: group 4105 CSG 7 SUSPEND requested 200 us after the no-chunk TILER_OOM "
                          "reply: held") != NULL,
    "board hold #1: OomSuspendTestUs 200 asks for a SUSPEND (origin 80) 200 us after the no-chunk reply and it is held, "
    "reason incremental rendering only");
  KCHECK(!OomSuspendWritten(F) && S->Origin == RKG_SUSP_TEST && S->SentAt == 0 &&
         (S->HeldAt - F->G.Queues[0].OomReplyAt) / 10u == 200u,
    "board hold #1: SUSPEND not written (CSG req %08lx), origin %02lx, sent %llu, held %llu us after the reply",
    (ULONG)F->CsgIn.Req, S->Origin, S->SentAt, (S->HeldAt - F->G.Queues[0].OomReplyAt) / 10u);
  kshim_clock_advance_us(1233u);
  OomJobDone(F);
  Mark = KmdLogMark();
  OomPoll(F);
  KCHECK(OomSuspendWritten(F) && S->SentAt != 0 &&
         KmdLogFind(Mark, "sched: group 4105 CSG 7 held SUSPEND (origin 80) sent after 1233 us: queue 0 TILER_OOM pending 0, "
                          "job progress 1, doorbell pending 0 (released #1)") != NULL,
    "board released #1: the job completed 1233 us into the hold, the SUSPEND goes out (CSG req %08lx)", (ULONG)F->CsgIn.Req);
  OomTeardown(F);
  KmdCaseEnd();

  KmdCaseBegin("oom-hold-ir-susp-arm64-2");
  F = OomSetup(C, &g_OomIrSuspSite2, 200u);
  S = &F->Eng->Slots[F->Slot].Susp;
  F->FwTakesDoorbell = TRUE;
  Mark = KmdLogMark();
  OomRaise(F);
  RkgSchedTilerOom(F->Eng);
  KCHECK(KmdLogFind(Mark, "sched: TILER_OOM group 4105 CSG 7 CS 0: heap 211000 vt_start 5 vt_end 4 frag_end 4 (in flight 1, "
                          "pending fragment 0) -> reply chunk 0 (0xc000009a); event pending when replied (req 00000501 ack 04000001)") != NULL &&
         KmdLogFind(Mark, "sched: group 4105 CSG 7 SUSPEND (origin 80) held: queue 0, incremental rendering after its no-chunk "
                          "TILER_OOM reply is still running (hold #2)") != NULL &&
         KmdLogFind(Mark, "sched: oom suspend test #2: group 4105 CSG 7 SUSPEND requested 200 us after the no-chunk TILER_OOM "
                          "reply: held") != NULL && !OomSuspendWritten(F),
    "board hold #2: replied with no chunk at vt_start 5 vt_end 4 frag_end 4, the diagnostic SUSPEND is held (CSG req %08lx)",
    (ULONG)F->CsgIn.Req);
  // 固件再报 TILER_OOM：事件轮当场翻的 CS 门铃这次还没被取走（开发板的放行行 doorbell pending 1）
  F->FwTakesDoorbell = FALSE;
  kshim_clock_advance_us(1099u);
  OomRaise(F);
  Mark = KmdLogMark();
  OomPoll(F);
  KCHECK(OomSuspendWritten(F) &&
         KmdLogFind(Mark, "sched: group 4105 CSG 7 held SUSPEND (origin 80) sent after 1099 us: queue 0 TILER_OOM pending 1, "
                          "job progress 0, doorbell pending 1 (released #2)") != NULL,
    "board released #2: the next TILER_OOM 1099 us into the hold sends the SUSPEND (CSG req %08lx)", (ULONG)F->CsgIn.Req);
  Refused = F->Heap.RefusedCount;
  Mark = KmdLogMark();
  RkgSchedTilerOom(F->Eng);
  KCHECK(OomEventPending(F) && F->Heap.RefusedCount == Refused + 1u &&
         KmdLogFind(Mark, "sched: TILER_OOM group 4105 CSG 7 CS 0 not replied: a SUSPEND (origin 80) is in flight, the event is "
                          "dropped with the slot and raised again after the resume (heap 211000 vt_start 5 vt_end 4 frag_end 4; "
                          "the new chunk 0, 0 = none, goes back to the heap; #1)") != NULL &&
         KmdLogFind(Mark, "-> reply chunk") == NULL,
    "board not replied #1: the TILER_OOM raised with the SUSPEND in flight stays unanswered (event pending %lu, refusals %lu -> %lu)",
    (ULONG)OomEventPending(F), Refused, F->Heap.RefusedCount);
  OomTeardown(F);
  KmdCaseEnd();
}

static VOID TestOomHoldBoard(const OOM_BOARD_CASE *C)
{
  char Case[64];

  (VOID)_snprintf_s(Case, sizeof(Case), _TRUNCATE, "oom-hold-%s", C->Name);
  KmdCaseBegin(Case);
  OOM_FIX *F = OomSetup(C, &g_OomSiteShrink, 0);
  RKG_CSG_SUSP *S = &F->Eng->Slots[F->Slot].Susp;

  OomReplyNoChunk(F, C);
  OomTakeDoorbell(F);
  kshim_clock_advance_us(C->SuspendUs);
  ULONG Mark = KmdLogMark();
  BOOLEAN Written = OomRequest(F, RKG_SUSP_PREEMPT);
  KCHECK(!Written && !OomSuspendWritten(F) && S->Origin == RKG_SUSP_PREEMPT && S->SentAt == 0 && S->HeldAt != 0 &&
         F->Eng->PreemptSuspWaits == 1 &&
         KmdLogFind(Mark, "SUSPEND (origin 08) held: queue 0, incremental rendering after its no-chunk TILER_OOM reply") != NULL,
    "%s (board %s): a preemption %lu us after the no-chunk reply is held, not written: written %lu, CSG req %08lx, origin %02lx, "
    "sent %llu, held at %llu, preempt waits %ld", C->Name, C->BoardHang ? "hang after the resume" : "kept running",
    C->SuspendUs, (ULONG)Written, (ULONG)F->CsgIn.Req, S->Origin, S->SentAt, S->HeldAt, F->Eng->PreemptSuspWaits);

  // 增量渲染期间（开发板上相邻两次 OOM 相隔 1～12 ms）照样暂缓
  kshim_clock_advance_us(5000);
  OomPoll(F);
  KCHECK(!OomSuspendWritten(F) && S->SentAt == 0,
    "%s: 5 ms later, no new TILER_OOM and no job progress: still held (CSG req %08lx)", C->Name, (ULONG)F->CsgIn.Req);

  // 固件再报 TILER_OOM（分块器停在等回复的点上）：发出，这次 OOM 不回复，留给恢复后固件再报。事件轮当场翻了这个 CS 的
  // 门铃请求位（门铃 pending 1），它不属于上一次回复，不挡放行
  OomRaise(F);
  Mark = KmdLogMark();
  F->Dev->TermAckDrop = 1;                           // 崩溃现场探针的开关：这一片不发 TERMINATE，注入值只用来打开挂起前后那两行
  OomPoll(F);
  F->Dev->TermAckDrop = 0;
  KCHECK(OomSuspendWritten(F) && S->SentAt != 0 &&
         KmdLogFind(Mark, "held SUSPEND (origin 08) sent after 5") != NULL &&
         KmdLogFind(Mark, "queue 0 TILER_OOM pending 1, job progress 0, doorbell pending 1") != NULL &&
         KmdLogFind(Mark, "X-T501 snap suspend-before slot") != NULL &&
         KmdLogFind(Mark, "X-T501 snap suspend-after slot") != NULL,
    "%s: the next TILER_OOM releases the hold: CSG req %08lx, sent at %llu, probe lines before %s after %s",
    C->Name, (ULONG)F->CsgIn.Req, S->SentAt,
    KmdLogFind(Mark, "suspend-before slot") ? "written" : "missing",
    KmdLogFind(Mark, "suspend-after slot") ? "written" : "missing");
  ULONG Refused = F->Heap.RefusedCount;
  Mark = KmdLogMark();
  RkgSchedTilerOom(F->Eng);
  KCHECK(OomEventPending(F) && F->Heap.RefusedCount == Refused + 1u &&
         KmdLogFind(Mark, "not replied: a SUSPEND (origin 08) is in flight") != NULL &&
         KmdLogFind(Mark, "-> reply chunk") == NULL,
    "%s: the TILER_OOM raised with the SUSPEND in flight is not answered: event pending %lu, refusals %lu -> %lu",
    C->Name, (ULONG)OomEventPending(F), Refused, F->Heap.RefusedCount);
  OomTeardown(F);
  KmdCaseEnd();
}

// main 原来按 g_OomBoard 逐条调 TestOomHoldBoard 的循环，拆分时原样挪到这里（表与用例都是本文件的 static）
VOID TestOomBoardAll(VOID)
{
  for (ULONG i = 0; i < RTL_NUMBER_OF(g_OomBoard); i++) {
    TestOomHoldBoard(&g_OomBoard[i]);
  }
}

// 暂缓规则的其余几支与上限。输入同开发板实测的 c2m-max2-x64 一次（379 µs）。
VOID TestOomHoldRules(VOID)
{
  const OOM_BOARD_CASE *C = &g_OomBoard[0];
  RKG_CSG_SUSP         *S;
  OOM_FIX              *F;
  ULONG                 Mark;

  // 放行点在回复路径上：暂缓中又来 TILER_OOM，调度线程这一轮先处理 OOM（没有经过挂起请求的重判）时，
  // RkgGroupProcessTilerOom 先按暂缓规则重判、发出 SUSPEND，再按"挂起在途"不回复
  KmdCaseBegin("oom-hold-next-in-reply");
  F = OomSetup(C, &g_OomSiteShrink, 0);
  S = &F->Eng->Slots[F->Slot].Susp;
  OomReplyNoChunk(F, C);
  OomTakeDoorbell(F);
  kshim_clock_advance_us(C->SuspendUs);
  KCHECK(!OomRequest(F, RKG_SUSP_PREEMPT), "held after the no-chunk reply");
  OomRaise(F);
  Mark = KmdLogMark();
  RkgSchedTilerOom(F->Eng);
  KCHECK(OomSuspendWritten(F) && OomEventPending(F) && KmdLogFind(Mark, "held SUSPEND (origin 08) sent after") != NULL &&
         KmdLogFind(Mark, "not replied: a SUSPEND (origin 08) is in flight") != NULL,
    "the TILER_OOM path sends the held SUSPEND and leaves that TILER_OOM unanswered (CSG req %08lx, event pending %lu)",
    (ULONG)F->CsgIn.Req, (ULONG)OomEventPending(F));
  OomTeardown(F);
  KmdCaseEnd();

  // 门铃：固件没确认带回复的 CS 门铃时两个原因都在；确认门铃之后仍等增量渲染，再报 TILER_OOM 才发出
  KmdCaseBegin("oom-hold-doorbell");
  F = OomSetup(C, &g_OomSiteShrink, 0);
  S = &F->Eng->Slots[F->Slot].Susp;
  OomReplyNoChunk(F, C);
  kshim_clock_advance_us(C->SuspendUs);
  Mark = KmdLogMark();
  KCHECK(!OomRequest(F, RKG_SUSP_PREEMPT) && !OomSuspendWritten(F) &&
         KmdLogFind(Mark, "held: queue 0, the firmware has not taken the doorbell of the last TILER_OOM reply, and incremental "
                          "rendering after its no-chunk reply is still running (hold #") != NULL,
    "held while CSG doorbell req %08lx ack %08lx differ on CS 0, and for incremental rendering",
    (ULONG)F->CsgIn.DoorbellReq, (ULONG)F->CsgOut.DoorbellAck);
  OomTakeDoorbell(F);
  OomPoll(F);
  KCHECK(!OomSuspendWritten(F), "the firmware took the doorbell: still held for incremental rendering (CSG req %08lx)",
    (ULONG)F->CsgIn.Req);
  OomRaise(F);
  OomPoll(F);
  KCHECK(OomSuspendWritten(F), "the next TILER_OOM sends it (CSG req %08lx)", (ULONG)F->CsgIn.Req);
  OomTeardown(F);
  KmdCaseEnd();

  // 作业完成：没再报 OOM、环的取出点前进了也放行
  KmdCaseBegin("oom-hold-job-progress");
  F = OomSetup(C, &g_OomSiteShrink, 0);
  S = &F->Eng->Slots[F->Slot].Susp;
  OomReplyNoChunk(F, C);
  OomTakeDoorbell(F);
  kshim_clock_advance_us(C->SuspendUs);
  KCHECK(!OomRequest(F, RKG_SUSP_PREEMPT), "held after the no-chunk reply");
  OomJobDone(F);
  OomPoll(F);
  // 放行行按进程计数、第 9 次起不再逐次写出（这里已过 8 次），只核对 SUSPEND 写出；放行行的原文由开发板回放用例
  // oom-hold-ir-susp-arm64-1 核对
  KCHECK(OomSuspendWritten(F) && S->HeldAt != 0 && S->SentAt != 0,
    "sent once the job completed (extract 0x80 -> 0x100; CSG req %08lx)", (ULONG)F->CsgIn.Req);
  OomTeardown(F);
  KmdCaseEnd();

  // 暂缓到上限照发，写 W 行；带抢占位的确认期限扣掉暂缓的时长
  KmdCaseBegin("oom-hold-cap");
  F = OomSetup(C, &g_OomSiteShrink, 0);
  S = &F->Eng->Slots[F->Slot].Susp;
  OomReplyNoChunk(F, C);
  OomTakeDoorbell(F);
  kshim_clock_advance_us(C->SuspendUs);
  (VOID)OomRequest(F, RKG_SUSP_PREEMPT);
  kshim_clock_advance_us(RKG_OOM_HOLD_CAP_US - 1u);
  OomPoll(F);
  KCHECK(!OomSuspendWritten(F), "the hold lasts until the cap: %u us - 1 us, still held", RKG_OOM_HOLD_CAP_US);
  kshim_clock_advance_us(1u);
  Mark = KmdLogMark();
  OomPoll(F);
  KCHECK(OomSuspendWritten(F) && KmdLogFind(Mark, "the cap of 100000 us: sent while queue 0 still waits") != NULL,
    "at the cap the SUSPEND is sent anyway with a W line (CSG req %08lx)", (ULONG)F->CsgIn.Req);
  KCHECK((S->SentAt - S->HeldAt) / 10u == RKG_OOM_HOLD_CAP_US &&
         RkgSuspPreemptLimitAfterHold(RKG_PREEMPT_ANSWER_LIMIT_US, (S->SentAt - S->HeldAt) / 10u) == 800000u,
    "a preemption held %llu us keeps 800000 us of the 900000 us answer limit for the ack", (S->SentAt - S->HeldAt) / 10u);
  OomTeardown(F);
  KmdCaseEnd();
}


// ---- tiler OOM：照 kbase 处理的两种情形（group.c 的 RkgGroupProcessTilerOom 开头注释 1～3） ----
// 游标不合理（frag_end > vt_end 或 vt_end ≥ vt_start）时照 kbase 的 handle_oom_event 按 in flight 1、pending 1 申请，
// 不判队列出错；堆到上限时回 0 块。输入：开发板实测的堆（2048 KiB、上限 2、堆上下文 0x211000、组 4193 在 CSG 1、
// 报之前 req 00000501 ack 04000001），游标取设想值 vt_start 27、vt_end 27、frag_end 27（vt_end = vt_start）。
static const OOM_SITE g_OomSiteBadStats = { 1u, 4193u, 27u, 27u, 27u, 0x00000501u, 0x00000001u };

VOID TestOomBadStats(VOID)
{
  const OOM_BOARD_CASE *C = &g_OomBoard[0];

  KmdCaseBegin("oom-bad-stats");
  OOM_FIX *F = OomSetup(C, &g_OomSiteBadStats, 0);
  ULONG    Mark = KmdLogMark();

  OomRaise(F);
  RkgSchedTilerOom(F->Eng);
  KCHECK(F->G.Group.FatalQueues == 0 && !F->G.Group.Fatal && F->G.Group.State == RKG_GROUP_ACTIVE &&
         KmdLogFind(Mark, "failed to extend the tiler heap") == NULL,
    "oom-bad-stats: statistics out of order do not kill the queue: fatal queues %lx, fatal %lu, state %lu",
    (ULONG)F->G.Group.FatalQueues, (ULONG)F->G.Group.Fatal, F->G.Group.State);
  KCHECK(KmdLogFind(Mark, "heap statistics out of order (vt_start 27 vt_end 27 frag_end 27): asking for a chunk with 1 "
                          "render pass(es) in flight and 1 fragment job(s) pending") != NULL &&
         KmdLogFind(Mark, "vt_start 27 vt_end 27 frag_end 27 (in flight 1, pending fragment 1) -> reply chunk 0") != NULL &&
         !OomEventPending(F) && F->CsIn.HeapStart == 0 && F->CsIn.HeapEnd == 0 && F->Heap.RefusedCount == 1u,
    "oom-bad-stats: asked with 1/1 like kbase, the heap at its limit refuses, the event is answered with no chunk: "
    "event pending %lu, heap_start %llx, refusals %lu", (ULONG)OomEventPending(F), F->CsIn.HeapStart, F->Heap.RefusedCount);
  OomTeardown(F);
  KmdCaseEnd();
}

// 处理时事件已不挂着（挂起再恢复时固件把 ack 置成 req）、或组的 VM 有过页错误：照 kbase 的 kbase_queue_oom_event 不处理，
// 不分块、不写 heap_start/end、不敲门铃。输入同开发板实测的 c2m-max2-x64 一次。
VOID TestOomNotPending(VOID)
{
  const OOM_BOARD_CASE *C = &g_OomBoard[0];

  KmdCaseBegin("oom-not-pending");
  OOM_FIX *F = OomSetup(C, &g_OomSiteShrink, 0);
  ULONG    Mark;
  ULONG    Rings;

  OomRaise(F);
  F->CsIn.Req = (F->CsIn.Req & ~CSF_CS_TILER_OOM) | (F->CsOut.Ack & CSF_CS_TILER_OOM);   // 固件恢复时 ack = req
  F->CsIn.HeapStart = F->CsIn.HeapEnd = 0x5A5A5000ull;                                   // 回复会改写它
  Rings = F->Doorbells;
  Mark = KmdLogMark();
  RkgSchedTilerOom(F->Eng);
  KCHECK(F->CsIn.HeapStart == 0x5A5A5000ull && F->CsIn.HeapEnd == 0x5A5A5000ull && F->Doorbells == Rings &&
         F->Heap.RefusedCount == 0u && F->G.Queues[0].OomReplyAt == 0 &&
         KmdLogFind(Mark, "not handled: event already acknowledged (req 04000501 ack 04000001)") != NULL &&
         KmdLogFind(Mark, "-> reply chunk") == NULL,
    "oom-not-pending: an acknowledged TILER_OOM is not handled: heap_start %llx, doorbell rung %lu time(s), refusals %lu",
    F->CsIn.HeapStart, F->Doorbells - Rings, F->Heap.RefusedCount);

  // VM 有过页错误：事件挂着也不处理
  OomRaise(F);
  F->Vm.UnhandledFault = TRUE;
  Rings = F->Doorbells;
  Mark = KmdLogMark();
  RkgSchedTilerOom(F->Eng);
  KCHECK(OomEventPending(F) && F->CsIn.HeapStart == 0x5A5A5000ull && F->Doorbells == Rings && F->Heap.RefusedCount == 0u &&
         KmdLogFind(Mark, "not handled: event pending (req 04000501 ack 00000001), group state 1, vm 31 page fault 1") != NULL,
    "oom-not-pending: a pending TILER_OOM of a VM with a page fault is not handled: event pending %lu, heap_start %llx, "
    "doorbell rung %lu time(s), refusals %lu", (ULONG)OomEventPending(F), F->CsIn.HeapStart, F->Doorbells - Rings,
    F->Heap.RefusedCount);
  OomTeardown(F);
  KmdCaseEnd();
}
// ---- 8. 命令流转储里一遍渲染的平铺器上下文（submit.c 的 RkgPfdTilerLog） ---------------------------------------------
// 读 GPU 内存换成一张按地址查的内存表（每项一行 64 字节），表里没有的地址按没有映射处理。核对每种行的原文、读不到时
// 写 not mapped、返回的行数与日志行数相同。开发板实测的输入：出错地址 0x10463000000（当作 Polygon List，没有映射）、
// 增长出的第 3 块 0x800000（TILER_OOM vt_start 4 vt_end 3 frag_end 3 -> reply chunk 800200）里块头之后的 0x800040
// （当作写进块里的 Polygon List），以及计算子队列 CS 2 的初始化流 015a0001fffda500 1700000000000003。流里的 MOVE48、
// 上下文与帧缓冲描述符的地址和字段是按 mesa 树 v10.xml 编出的设想值。另一组用开发板实测的页错误现场 cs1 的原文：帧缓冲描述符
// 1e3fa01c0、平铺器上下文 1e3fa0140 的字 0～13（Polygon List 00080000009f5480，completed 0x800200 / 0x400200）、
// 第二行（Private state 字 24 为 0x133）、堆描述符 1fffdf000（base 600000 bottom 731b40 top 7bc800）、0x9f5480 起两行
// （e40001d898041c86 3f00010463800000 …），出错地址 0x1ce98041680。Polygon List 之下两行是按两行原文的步长往回推的
// 推算值（hosttest_sched.c 的 SrcRecord 同一推法），其中 0x9f5430 的 e40001ce980416d2 按掩码等于出错地址。
typedef struct {
  ULONG64 Va;
  ULONG64 W[8];
} PFD_MEM_LINE;

static const PFD_MEM_LINE g_PfdMem[] = {
  // 帧缓冲描述符：第 8 个字（32 位字 14～15）是平铺器上下文
  { 0x1E4011000ull, { 0, 0, 0, 0, 0, 0, 0, 0x1E4030000ull } },
  { 0x1E4012000ull, { 0, 0, 0, 0, 0, 0, 0, 0 } },  // 只清屏的通道：没有平铺器上下文
  // 平铺器上下文：Polygon List 是出错地址；fb 1920x1080、Hierarchy Mask 0xFFF、heap 0x1FFFD0000、几何缓冲 0x1FFFD1000
  { 0x1E4030000ull, { 0x0000010463000000ull, 0x0437077F00000FFFull, 0x1234567800000000ull, 0x00000001FFFD0000ull,
                      0x00000001FFFD1010ull, 0, 0, 0 } },
  // 平铺器上下文：Polygon List 在增长块 0x800000 的块头之后
  { 0x1E4030080ull, { 0x0000000000800040ull, 0x0437077F00000FFFull, 0, 0x00000001FFFD0000ull, 0x00000001FFFD1010ull,
                      0x0000000000800040ull, 0x0000000000800040ull, 0 } },
  // 平铺器上下文：Polygon List 还是 0
  { 0x1E4030100ull, { 0, 0x0437077F00000FFFull, 0, 0x00000001FFFD0000ull, 0x00000001FFFD1010ull, 0, 0, 0 } },
  { 0x800040ull, { 0x0000000000600200ull, 0x0000000000800200ull, 0, 0, 0, 0, 0, 0x00000000000000FFull } },
  // [board] 第 848 包 D 段的堆描述符 1fffdf000：当前块 0x600000，bottom 731b40，top 7bc800
  { 0x1FFFDF000ull, { 0x0020000000000029ull, 0x600000ull, 0x731B40ull, 0x7BC800ull, 0, 0, 0, 0 } },
  // [board] 第 848 包 D 段：帧缓冲描述符 1e3fa01c0 → 平铺器上下文 1e3fa0140，字 0～13 与第二行原文
  { 0x1E3FA01C0ull, { 0, 0, 0, 0, 0, 0, 0, 0x1E3FA0140ull } },
  { 0x1E3FA0140ull, { 0x00080000009F5480ull, 0x0437077F000000FEull, 0, 0x00000001FFFDF000ull, 0x00000001FFFE0010ull,
                      0x0000000000800200ull, 0x0000000000400200ull, 0 } },
  { 0x1E3FA0180ull, { 0, 0, 0, 0, 0x0000000000000133ull, 0, 0, 0 } },
  // Polygon List 之下两行（推算值：往回第 8～1 条记录）
  { 0x9F5400ull, { 0xE40001C898041366ull, 0x3D00010463800000ull, 0xE40001CA9804148Aull, 0x3D40010463800000ull,
                   0xE40001CC980415AEull, 0x3D80010463800000ull, 0xE40001CE980416D2ull, 0x3DC0010463800000ull } },
  { 0x9F5440ull, { 0xE40001D0980417F6ull, 0x3E00010463800000ull, 0xE40001D29804191Aull, 0x3E40010463800000ull,
                   0xE40001D498041A3Eull, 0x3E80010463800000ull, 0xE40001D698041B62ull, 0x3EC0010463800000ull } },
  // [board] 低 48 位 0x9f5480 起两行原文
  { 0x9F5480ull, { 0xE40001D898041C86ull, 0x3F00010463800000ull, 0xE40001DA98041DAAull, 0x3F40010463800000ull,
                   0xE40001DC98041ECEull, 0x3F80010463800000ull, 0xE40001DE98041FF2ull, 0x3FC0010463800000ull } },
  { 0x9F54C0ull, { 0xE40001E098042116ull, 0x3C00010463C00000ull, 0xE40001E29804223Aull, 0x3C40010463C00000ull,
                   0xE40001E49804235Eull, 0x3C80010463C00000ull, 0xE40001E698042482ull, 0x3CC0010463C00000ull } },
};

// 逐字查表：每个字找覆盖它的那一行；从第一个没有行覆盖的字起算没有映射，返回此前读到的字数（与 RkgPagingGpuRead
// 一样，可以跨行连续读）。
static uint32_t PfdMemRead(void *Arg, uint64_t Va, uint64_t *W, uint32_t Words)
{
  UNREFERENCED_PARAMETER(Arg);
  for (uint32_t k = 0; k < Words; k++) {
    uint64_t At = Va + (uint64_t)k * 8u;
    ULONG    i;

    for (i = 0; i < RTL_NUMBER_OF(g_PfdMem); i++) {
      if (At >= g_PfdMem[i].Va && At - g_PfdMem[i].Va < sizeof(g_PfdMem[i].W)) {
        break;
      }
    }
    if (i == RTL_NUMBER_OF(g_PfdMem)) {
      return k;                                      // 从这个字起没有映射
    }
    W[k] = g_PfdMem[i].W[(At - g_PfdMem[i].Va) / 8u];
  }
  return Words;
}

VOID TestPfdTilerLog(VOID)
{
  static const ULONG64 Frag[4] = {
    0x01280001E4011001ull,                            // MOVE48 r40 帧缓冲描述符 | 标志 1
    0x01260001E4030000ull,                            // MOVE48 r38：不是 FBD_POINTER，不跟
    0x01280001E4060001ull,                            // 帧缓冲描述符读不到
    0x01280001E4012001ull,                            // 只清屏的通道
  };
  static const ULONG64 Vt[4] = {
    0x01280001E4030080ull,                            // MOVE48 r40 平铺器上下文
    0x01280001E4050000ull,                            // 平铺器上下文读不到
    0x01280001E4030100ull,                            // Polygon List 为 0
    0x0300000000000000ull,                            // 别的指令
  };
  static const ULONG64 Init[2] = { 0x015A0001FFFDA500ull, 0x1700000000000003ull };
  static const ULONG64 Board[1] = { 0x01280001E3FA01C1ull };   // [board] 片元流 +120 的 MOVE48 r40 1e3fa01c1
  RKG_PFS_CTX_SET Set;
  ULONG Mark;
  ULONG N;

  KmdCaseBegin("pfdump-tiler-ctx");
  RtlZeroMemory(&Set, sizeof(Set));
  // 片元子队列 CS 1：经帧缓冲描述符找平铺器上下文
  Mark = KmdLogMark();
  N = RkgPfdTilerLog(3u, RKG_PFS_CS_FRAG, RkgPfsCsRole(RKG_PFS_CS_FRAG, 0u, 0u), Frag, RTL_NUMBER_OF(Frag), 0x10463000000ull, PfdMemRead, NULL, &Set, NULL);
  KCHECK(KmdLogFind(Mark, "pfdump #3 cs1 fbd 1e4011000 (mov48 r40 1e4011001 at stream +0): tiler_ctx 1e4030000") != NULL &&
         KmdLogFind(Mark, "pfdump #3 cs1 tiler ctx 1e4030000 (fbd 1e4011000): polygon_list 10463000000 (va 10463000000, high 16 "
                          "bits 0000) heap 1fffd0000 geom_buf "
                          "1fffd1000 geom_buf_size 65536 completed_top 0 completed_bottom 0 hierarchy_mask 0x0fff sample_pattern 0 "
                          "fb 1920x1080 layers 1 layer_offset 0; words 0-13 0000010463000000 0437077f00000fff "
                          "1234567800000000 00000001fffd0000 00000001fffd1010 0000000000000000 0000000000000000") != NULL,
    "pfdump-tiler-ctx: cs1 follows the framebuffer descriptor (flag bits dropped) to tiler ctx 1e4030000 and writes words 0-13 "
    "as fields");
  KCHECK(KmdLogFind(Mark, "pfdump #3 cs1 polygon list 10463000000 -80 (tiler ctx 1e4030000): not mapped") != NULL &&
         KmdLogFind(Mark, "pfdump #3 cs1 polygon list 10463000000 -40 (tiler ctx 1e4030000): not mapped") != NULL &&
         KmdLogFind(Mark, "pfdump #3 cs1 polygon list 10463000000 +0 (tiler ctx 1e4030000): not mapped") != NULL &&
         KmdLogFind(Mark, "pfdump #3 cs1 polygon list 10463000000 +40 (tiler ctx 1e4030000): not mapped") != NULL,
    "pfdump-tiler-ctx: the polygon list at the board fault va 10463000000 is not mapped, the two lines below it and the two "
    "lines from it say so");
  KCHECK(KmdLogFind(Mark, "pfdump #3 cs1 tiler ctx 1e4030000 +40: not mapped") != NULL &&
         KmdLogFind(Mark, "pfdump #3 cs1 heap desc 1fffd0000 (tiler ctx 1e4030000): not mapped") != NULL &&
         KmdLogFind(Mark, "pfdump #3 cs1 polygon list 10463000000 scan (tiler ctx 1e4030000): 0 of 262144 byte(s) read, the "
                          "first 262144 byte(s), no completed chunk ends within them; 0 zero, 0 in completed chunk(s), 0 in the "
                          "current chunk (heap desc not read), 0 other") != NULL &&
         KmdLogFind(Mark, "pfdump #3 cs1 polygon list 10463000000 source (tiler ctx 1e4030000): fault va 10463000000; words "
                          "equal to it under mask 0000ffffffffff80 in 0 chunk(s) []: 0 of 0 byte(s) read, 0 hit(s); no nonzero "
                          "word read") != NULL,
    "pfdump-tiler-ctx: the second context line, the heap descriptor and the scan say not mapped / 0 of 262144 byte(s) read; "
    "with no completed chunk and no heap descriptor the source search has no chunk to read");
  KCHECK(KmdLogFind(Mark, "pfdump #3 cs1 fbd 1e4060000 (mov48 r40 1e4060001 at stream +10): not mapped") != NULL &&
         KmdLogFind(Mark, "pfdump #3 cs1 fbd 1e4012000 (mov48 r40 1e4012001 at stream +18): tiler_ctx 0") != NULL &&
         KmdLogFind(Mark, "pfdump #3 cs1 tiler ctx 0 (fbd 1e4012000): null, not read") != NULL &&
         KmdLogFind(Mark, "1e4030000 at stream +8") == NULL,
    "pfdump-tiler-ctx: an unmapped descriptor writes not mapped, a clear-only pass has tiler ctx 0, MOVE48 r38 is not followed");
  KCHECK(N == 13u && KmdLogCount(Mark, "pfdump #3 cs1 ") == 13u,
    "pfdump-tiler-ctx: cs1 returns %lu line(s) and logged %lu (want 13 and 13)", N, KmdLogCount(Mark, "pfdump #3 cs1 "));
  KCHECK(Set.N == 1u && Set.Va[0] == 0x1E4030000ull,
    "pfdump-tiler-ctx: the fragment stream hands its tiler ctx 1e4030000 to the snapshot ring, not the clear-only pass's 0 "
    "(%lu ctx, first %llx)", (ULONG)Set.N, Set.Va[0]);

  // 顶点与分块子队列 CS 0：MOVE48 r40 的目标就是平铺器上下文
  Mark = KmdLogMark();
  N = RkgPfdTilerLog(3u, RKG_PFS_CS_VT, RkgPfsCsRole(RKG_PFS_CS_VT, 0u, 0u), Vt, RTL_NUMBER_OF(Vt), 0u, PfdMemRead, NULL, &Set, NULL);
  KCHECK(KmdLogFind(Mark, "pfdump #3 cs0 tiler ctx 1e4030080 (mov48 r40 at stream +0): polygon_list 800040 (va 800040, high 16 "
                          "bits 0000) heap 1fffd0000 "
                          "geom_buf 1fffd1000 geom_buf_size 65536 completed_top 800040 completed_bottom 800040 hierarchy_mask "
                          "0x0fff") != NULL &&
         KmdLogFind(Mark, "pfdump #3 cs0 polygon list 800040 +0 (tiler ctx 1e4030080): 0000000000600200 0000000000800200 "
                          "0000000000000000 0000000000000000 0000000000000000 0000000000000000 0000000000000000 "
                          "00000000000000ff") != NULL &&
         KmdLogFind(Mark, "pfdump #3 cs0 polygon list 800040 +40 (tiler ctx 1e4030080): not mapped") != NULL,
    "pfdump-tiler-ctx: cs0 reads the polygon list inside the grown chunk 800000 (first line mapped, second not)");
  KCHECK(KmdLogFind(Mark, "pfdump #3 cs0 polygon list 800040 scan (tiler ctx 1e4030080): 64 of 262080 byte(s) read, to the end "
                          "of the completed_top chunk 800000; 5 zero, 1 in completed chunk(s), 0 in the current chunk (heap desc "
                          "not read), 2 other: +0 0000000000600200, +38 00000000000000ff") != NULL &&
         KmdLogFind(Mark, "pfdump #3 cs0 polygon list 800040 -80 (tiler ctx 1e4030080): not mapped") != NULL &&
         KmdLogFind(Mark, "pfdump #3 cs0 polygon list 800040 -40 (tiler ctx 1e4030080): not mapped") != NULL &&
         KmdLogFind(Mark, "pfdump #3 cs0 polygon list 800040 source (tiler ctx 1e4030080): no page fault recorded for this vm, "
                          "not searched") != NULL,
    "pfdump-tiler-ctx: the scan stops where the memory ends (64 of 262080 bytes up to the 256 KiB chunk end) and lists the "
    "two words outside chunk 800000; a VM without a page fault is not searched for a source");
  KCHECK(KmdLogFind(Mark, "pfdump #3 cs0 tiler ctx 1e4050000 (mov48 r40 at stream +8): not mapped") != NULL &&
         KmdLogFind(Mark, "pfdump #3 cs0 polygon list 0 (tiler ctx 1e4030100): null, not read") != NULL &&
         N == 14u && KmdLogCount(Mark, "pfdump #3 cs0 ") == 14u && Set.N == 1u,
    "pfdump-tiler-ctx: an unmapped tiler ctx writes not mapped, a zero polygon list is not read, the vertex/tiler stream adds "
    "no ctx to the set; %lu line(s), logged %lu (want 14), %lu ctx", N, KmdLogCount(Mark, "pfdump #3 cs0 "), (ULONG)Set.N);

  // 计算子队列不找；流里没有 r40 时写一行 none
  Mark = KmdLogMark();
  N = RkgPfdTilerLog(3u, 2u, RkgPfsCsRole(2u, 0u, 0u), Init, RTL_NUMBER_OF(Init), 0u, PfdMemRead, NULL, NULL, NULL);
  ULONG N2 = RkgPfdTilerLog(3u, RKG_PFS_CS_VT, RkgPfsCsRole(RKG_PFS_CS_VT, 0u, 0u), Init, RTL_NUMBER_OF(Init), 0u, PfdMemRead, NULL, NULL, NULL);
  KCHECK(N == 0u && KmdLogFind(Mark, "pfdump #3 cs2") == NULL && N2 == 1u &&
         KmdLogFind(Mark, "pfdump #3 cs0 tiler ctx: none (no MOVE48 r40 in 2 stream word(s))") != NULL,
    "pfdump-tiler-ctx: [board] the compute init stream (MOVE48 r90 1fffda500) gives no tiler ctx: cs2 %lu line(s), as cs0 %lu "
    "line(s) saying none", N, N2);

  // [board] 第 848 包 D 段的平铺器上下文：Polygon List 高 16 位 0008，按低 48 位 0x9f5480 读；块 0x800000 到块尾 0xab80
  // 字节；出错地址 0x1ce98041680
  Mark = KmdLogMark();
  N = RkgPfdTilerLog(5u, RKG_PFS_CS_FRAG, RkgPfsCsRole(RKG_PFS_CS_FRAG, 0u, 0u), Board, RTL_NUMBER_OF(Board), 0x1CE98041680ull, PfdMemRead, NULL, &Set, NULL);
  KCHECK(KmdLogFind(Mark, "pfdump #5 cs1 fbd 1e3fa01c0 (mov48 r40 1e3fa01c1 at stream +0): tiler_ctx 1e3fa0140") != NULL &&
         KmdLogFind(Mark, "pfdump #5 cs1 tiler ctx 1e3fa0140 (fbd 1e3fa01c0): polygon_list 80000009f5480 (va 9f5480, high 16 bits "
                          "0008) heap 1fffdf000 geom_buf 1fffe0000 geom_buf_size 65536 completed_top 800200 completed_bottom "
                          "400200 hierarchy_mask 0x00fe sample_pattern 0 fb 1920x1080 layers 1 layer_offset 0; words 0-13 "
                          "00080000009f5480 0437077f000000fe 0000000000000000 00000001fffdf000 00000001fffe0010 "
                          "0000000000800200 0000000000400200") != NULL,
    "pfdump-tiler-ctx: [board] the D context line shows polygon_list 80000009f5480 as va 9f5480 with high bits 0008");
  KCHECK(KmdLogFind(Mark, "pfdump #5 cs1 tiler ctx 1e3fa0140 +40: 0000000000000000 0000000000000000 0000000000000000 "
                          "0000000000000000 0000000000000133 0000000000000000 0000000000000000 0000000000000000") != NULL &&
         KmdLogFind(Mark, "pfdump #5 cs1 heap desc 1fffdf000 (tiler ctx 1e3fa0140): size 2097152 base 600000 bottom 731b40 top "
                          "7bc800; words 0-7 0020000000000029 0000000000600000 0000000000731b40 00000000007bc800") != NULL,
    "pfdump-tiler-ctx: [board] the second context line (words 16-31) and the heap descriptor read as on the board");
  KCHECK(KmdLogFind(Mark, "pfdump #5 cs1 polygon list 9f5480 -80 (tiler ctx 1e3fa0140): e40001c898041366 3d00010463800000 "
                          "e40001ca9804148a 3d40010463800000 e40001cc980415ae 3d80010463800000 e40001ce980416d2 "
                          "3dc0010463800000") != NULL &&
         KmdLogFind(Mark, "pfdump #5 cs1 polygon list 9f5480 -40 (tiler ctx 1e3fa0140): e40001d0980417f6") != NULL &&
         KmdLogFind(Mark, "pfdump #5 cs1 polygon list 9f5480 +0 (tiler ctx 1e3fa0140): e40001d898041c86 3f00010463800000 "
                          "e40001da98041daa 3f40010463800000 e40001dc98041ece 3f80010463800000 e40001de98041ff2 "
                          "3fc0010463800000") != NULL &&
         KmdLogFind(Mark, "pfdump #5 cs1 polygon list 9f5480 +40 (tiler ctx 1e3fa0140): e40001e098042116 3c00010463c00000") != NULL &&
         KmdLogFind(Mark, "polygon list 80000009f5480") == NULL,
    "pfdump-tiler-ctx: [board] the two lines below va 9f5480 come before the two lines from it; all are read at the 48-bit va");
  KCHECK(KmdLogFind(Mark, "pfdump #5 cs1 polygon list 9f5480 scan (tiler ctx 1e3fa0140): 128 of 43904 byte(s) read, to the end "
                          "of the completed_top chunk 800000; 0 zero, 0 in completed chunk(s), 0 in the current chunk 600000, "
                          "16 other: +0 e40001d898041c86, +8 3f00010463800000, +10 e40001da98041daa, +18 3f40010463800000")
           != NULL,
    "pfdump-tiler-ctx: [board] the scan of the two board lines ends as the board line does (first four others) and names the "
    "current chunk 600000");
  KCHECK(KmdLogFind(Mark, "pfdump #5 cs1 polygon list 9f5480 source (tiler ctx 1e3fa0140): fault va 1ce98041680; words equal to "
                          "it under mask 0000ffffffffff80 in 3 chunk(s) [800000 400000 600000(current)]: 320 of 6291456 byte(s) "
                          "read, 1 hit(s): 9f5430 (-50) e40001ce980416d2") != NULL,
    "pfdump-tiler-ctx: [board] the source search covers the completed chunks 800000, 400000 and the current chunk 600000 and "
    "finds the word 0x50 below the polygon list whose low 48 bits under the mask are the fault va");
  KCHECK(N == 10u && KmdLogCount(Mark, "pfdump #5 cs1 ") == 10u,
    "pfdump-tiler-ctx: [board] cs1 returns %lu line(s) and logged %lu (want 10 and 10)", N, KmdLogCount(Mark, "pfdump #5 cs1 "));
  KCHECK(Set.N == 2u && Set.Va[1] == 0x1E3FA0140ull,
    "pfdump-tiler-ctx: [board] the D fragment tiler ctx 1e3fa0140 joins the set after 1e4030000 (%lu ctx)", (ULONG)Set.N);
  KmdCaseEnd();
}

// ---- 8b. 片元作业开始时的快照环（submit.c 的 RkgPfdPlistSnapLog） ---------------------------------------------------
// 内存三段：同步对象数组整块分配（0xac0 字节，头在 +0x80、8 个槽从 +0xc0 起）、此刻的平铺器上下文 128 字节、此刻的分块
// 指针表开头 128 字节。开发板实测的输入：P 段同步对象数组 0x1fffda000（同
// 一驱动的 frag_diag 单测）、平铺器上下文 0x1fffc6140 的 16 个字与分块指针表 0x7e4680 的 +0、+40 两行原文。槽里的内容
// 按 mesa 单测 panvk_frag_diag 第 5 节写入一侧的结果构造（第一遍写第 0 槽，序号 1，state read）。
#define PSNAP_SYNC   0x1FFFDA000ull
#define PSNAP_CTX    0x1FFFC6140ull
#define PSNAP_TABLE  0x7E4680ull

typedef struct {
  ULONG64 Sync[0xAC0u / 8u];
  ULONG64 Ctx[16];
  ULONG64 Table[16];
} PSNAP_MEM;

static const ULONG64 g_PsnapCtx[16] = {
  0x00080000007E4680ull, 0x0437077F000000FEull, 0, 0x00000001FFFDF000ull, 0x00000001FFFE0010ull,
  0x0000000000600200ull, 0x0000000000600200ull, 0, 0, 0, 0, 0, 0x0000000000000126ull, 0, 0, 0,
};
static const ULONG64 g_PsnapTable[16] = {
  0x3F00010463000000ull, 0xE400019A98032DA2ull, 0x3F40010463000000ull, 0xE400019C98032EC6ull,
  0x3F80010463000000ull, 0xE400019E98032FEAull, 0x3FC0010463000000ull, 0xE40001A09803310Eull,
  0x3C00010463400000ull, 0xE40001A298033232ull, 0x3C40010463400000ull, 0xE40001A498033356ull,
  0x3C80010463400000ull, 0xE40001A69803347Aull, 0x3CC0010463400000ull, 0xE40001A89803359Eull,
};

static uint32_t PsnapMemRead(void *Arg, uint64_t Va, uint64_t *W, uint32_t Words)
{
  const PSNAP_MEM *M = (const PSNAP_MEM *)Arg;

  for (uint32_t k = 0; k < Words; k++) {
    uint64_t At = Va + (uint64_t)k * 8u;

    if (At >= PSNAP_SYNC && At - PSNAP_SYNC < sizeof(M->Sync)) {
      W[k] = M->Sync[(At - PSNAP_SYNC) / 8u];
    } else if (At >= PSNAP_CTX && At - PSNAP_CTX < sizeof(M->Ctx)) {
      W[k] = M->Ctx[(At - PSNAP_CTX) / 8u];
    } else if (At >= PSNAP_TABLE && At - PSNAP_TABLE < sizeof(M->Table)) {
      W[k] = M->Table[(At - PSNAP_TABLE) / 8u];
    } else {
      return k;
    }
  }
  return Words;
}

// 槽 Slot：序号、state、平铺器上下文地址，ctx 与（Table 不为 NULL 时）table 两段
static VOID PsnapSlotSet(PSNAP_MEM *M, ULONG Slot, ULONG Seq, ULONG State, ULONG64 Ctx, const ULONG64 *Table)
{
  ULONG64 *S = &M->Sync[(RKG_PFS_PSNAP_SLOT0 + Slot * RKG_PFS_PSNAP_SLOT_BYTES) / 8u];

  RtlZeroMemory(S, RKG_PFS_PSNAP_SLOT_BYTES);
  S[0] = ((ULONG64)State << 32) | Seq;
  S[1] = Ctx;
  RtlCopyMemory(&S[RKG_PFS_PSNAP_CTX_WORD], g_PsnapCtx, sizeof(g_PsnapCtx));
  if (Table != NULL) {
    RtlCopyMemory(&S[RKG_PFS_PSNAP_TABLE_WORD], Table, 16u * 8u);
  }
}

// D3D12 组的角色（Parameters\PfHeapAll，增量渲染页错误的探针）：带硬件队列的组 6 条队列，片元硬件队列是 CS 4（dynamic-indexing
// 失败现场 group 4369 的 create hw queue … cs 3|4|5）。PfHeapAll 开时 CS 4 按片元认，先读帧缓冲描述符、写 cs4 fbd 与 cs4 tiler ctx
// 各行，Vm 给出时另写 Polygon List 所在块的头尾（这里的 VM 没有堆池，写一行 no tiler heap pool）；关时 CS 4 不认，一行不写，
// 与原来相同。内存表与流同 pfdump-tiler-ctx。
VOID TestPfdD3d12Roles(VOID)
{
  static const ULONG64 Frag[1] = { 0x01280001E4011001ull };   // MOVE48 r40 帧缓冲描述符 | 标志 1
  static const ULONG64 Vt[1] = { 0x01280001E4030080ull };     // MOVE48 r40 平铺器上下文
  static RKG_VM        Vm;
  PGPU_DEVICE          Dev;
  RKG_PFS_CTX_SET      Set;
  ULONG                Mark;
  ULONG                N;

  KmdCaseBegin("pfdump-d3d12-roles");
  Dev = SchedDevAdd();
  RtlZeroMemory(&Vm, sizeof(Vm));
  Vm.Eng = RkgEng(Dev);
  Vm.Id = 33u;
  Vm.Ref = 1;
  RkgLockInit(&Vm.HeapLock);
  RtlZeroMemory(&Set, sizeof(Set));
  Mark = KmdLogMark();
  N = RkgPfdTilerLog(7u, 4u, RkgPfsCsRole(4u, 6u, 1u), Frag, RTL_NUMBER_OF(Frag), 0x810430018100ull, PfdMemRead, NULL, &Set, &Vm);
  KCHECK(KmdLogFind(Mark, "pfdump #7 cs4 fbd 1e4011000 (mov48 r40 1e4011001 at stream +0): tiler_ctx 1e4030000") != NULL &&
         KmdLogFind(Mark, "pfdump #7 cs4 tiler ctx 1e4030000 (fbd 1e4011000): polygon_list 10463000000") != NULL &&
         KmdLogFind(Mark, "pfdump #7 cs4 polygon list 10463000000: vm 33 has no tiler heap pool") != NULL &&
         Set.N == 1u && Set.Va[0] == 0x1E4030000ull && N == KmdLogCount(Mark, "pfdump #7 cs4 "),
    "pfdump-d3d12-roles: PfHeapAll 1, 6 queues: CS 4 reads the fbd and the tiler ctx as the fragment queue and asks the heap for "
    "the chunk edges (%lu line(s), %lu logged, %lu fragment ctx)", N, KmdLogCount(Mark, "pfdump #7 cs4 "), (ULONG)Set.N);
  Mark = KmdLogMark();
  N = RkgPfdTilerLog(7u, 3u, RkgPfsCsRole(3u, 6u, 1u), Vt, RTL_NUMBER_OF(Vt), 0u, PfdMemRead, NULL, NULL, NULL);
  KCHECK(KmdLogFind(Mark, "pfdump #7 cs3 tiler ctx 1e4030080 (mov48 r40 at stream +0): polygon_list 800040") != NULL &&
         KmdLogFind(Mark, "pfdump #7 cs3 fbd") == NULL && KmdLogFind(Mark, " head +") == NULL &&
         KmdLogFind(Mark, "tiler heap") == NULL && N != 0u,
    "pfdump-d3d12-roles: CS 3 is the vertex/tiler queue (MOVE48 r40 is the tiler ctx itself); Vm NULL writes no chunk edges");
  Mark = KmdLogMark();
  N = RkgPfdTilerLog(7u, 4u, RkgPfsCsRole(4u, 6u, 0u), Frag, RTL_NUMBER_OF(Frag), 0x810430018100ull, PfdMemRead, NULL, NULL, NULL);
  KCHECK(N == 0u && KmdLogFind(Mark, "pfdump #7 cs4") == NULL,
    "pfdump-d3d12-roles: PfHeapAll 0: CS 4 is not read (as before), %lu line(s)", N);
  Mark = KmdLogMark();
  N = RkgPfdTilerLog(7u, 1u, RkgPfsCsRole(1u, 6u, 1u), Frag, RTL_NUMBER_OF(Frag), 0x810430018100ull, PfdMemRead, NULL, NULL, NULL);
  KCHECK(N == 0u && KmdLogFind(Mark, "pfdump #7 cs1") == NULL,
    "pfdump-d3d12-roles: PfHeapAll 1, 6 queues: the group-creation CS 1 is not read, %lu line(s)", N);
  KmdDevRemove(Dev);
  KmdCaseEnd();
}

VOID TestPfdPlistSnapLog(VOID)
{
  static PSNAP_MEM M;
  RKG_PFS_CTX_SET  Set;
  ULONG64         *Hdr = &M.Sync[RKG_PFS_SYNC_PSNAP / 8u];
  ULONG            Mark;
  ULONG            N;

  KmdCaseBegin("pfdump-plist-snap");
  RtlZeroMemory(&M, sizeof(M));
  RtlCopyMemory(M.Ctx, g_PsnapCtx, sizeof(M.Ctx));
  RtlCopyMemory(M.Table, g_PsnapTable, sizeof(M.Table));
  RtlZeroMemory(&Set, sizeof(Set));
  Set.N = 1u;
  Set.Va[0] = PSNAP_CTX;

  // 标志关：+0x80 一行 magic 对不上，一行 off；上下文第一个字不像地址时不写；头读不到写 not mapped
  Mark = KmdLogMark();
  N = RkgPfdPlistSnapLog(7u, PSNAP_SYNC, &Set, PsnapMemRead, &M);
  KCHECK(N == 1u && KmdLogFind(Mark, "pfdump #7 plist snap 1fffda080: off (magic 00000000 slots 0 slot_bytes 0x0)") != NULL &&
         KmdLogCount(Mark, "pfdump #7 plist snap") == 1u,
    "pfdump-plist-snap: with frag_plist_snap off the header line says off (%lu line(s))", N);
  Mark = KmdLogMark();
  N = RkgPfdPlistSnapLog(7u, 0u, &Set, PsnapMemRead, &M);
  ULONG N2 = RkgPfdPlistSnapLog(7u, 0x1E0000000ull, &Set, PsnapMemRead, &M);
  KCHECK(N == 0u && N2 == 1u && KmdLogFind(Mark, "pfdump #7 plist snap 1e0000080: not mapped") != NULL &&
         KmdLogCount(Mark, "pfdump #7 plist snap") == 1u,
    "pfdump-plist-snap: syncobjs 0 writes nothing, an unmapped header writes not mapped (%lu, %lu line(s))", N, N2);

  // [board] 标志开，第一遍：第 0 槽 seq 1 读了表，此刻上下文与表都与快照相同
  Hdr[0] = ((ULONG64)1u << 32) | RKG_PFS_PSNAP_MAGIC;
  Hdr[1] = ((ULONG64)RKG_PFS_PSNAP_SLOTS << 32) | 1u;
  Hdr[2] = RKG_PFS_PSNAP_SLOT_BYTES;
  PsnapSlotSet(&M, 0u, 1u, RKG_PFS_PSNAP_READ, PSNAP_CTX, g_PsnapTable);
  Mark = KmdLogMark();
  N = RkgPfdPlistSnapLog(7u, PSNAP_SYNC, &Set, PsnapMemRead, &M);
  KCHECK(KmdLogFind(Mark, "pfdump #7 plist snap 1fffda080: count 1 next 1, 8 slot(s) of 0x140 byte(s) from 1fffda0c0") != NULL &&
         KmdLogFind(Mark, "pfdump #7 plist snap slot 0: seq 1 state read tiler ctx 1fffc6140 polygon_list 80000007e4680 "
                          "completed_top 600200 completed_bottom 600200 private 126; now: ctx 0 word(s) differ (mask 0000), "
                          "table 7e4680 0 word(s) differ (mask 0000)") != NULL,
    "pfdump-plist-snap: [board] the header and the slot 0 line (P-segment context fields, nothing changed since the snapshot)");
  KCHECK(KmdLogFind(Mark, "pfdump #7 plist snap for tiler ctx 1fffc6140: slot 0 seq 1 state read (1 slot(s) match, newest "
                          "taken)") != NULL &&
         KmdLogFind(Mark, "pfdump #7 plist snap slot 0 ctx 1fffc6140 +0 at fragment start: 00080000007e4680 0437077f000000fe "
                          "0000000000000000 00000001fffdf000 00000001fffe0010 0000000000600200 0000000000600200 "
                          "0000000000000000") != NULL &&
         KmdLogFind(Mark, "pfdump #7 plist snap slot 0 ctx 1fffc6140 +40 at fragment start: 0000000000000000 0000000000000000 "
                          "0000000000000000 0000000000000000 0000000000000126") != NULL &&
         KmdLogFind(Mark, "pfdump #7 plist snap slot 0 table 7e4680 +0 at fragment start: 3f00010463000000 e400019a98032da2 "
                          "3f40010463000000 e400019c98032ec6 3f80010463000000 e400019e98032fea 3fc0010463000000 "
                          "e40001a09803310e") != NULL &&
         KmdLogFind(Mark, "pfdump #7 plist snap slot 0 table 7e4680 +40 at fragment start: 3c00010463400000") != NULL &&
         KmdLogFind(Mark, "+0 now:") == NULL && KmdLogFind(Mark, "+40 now:") == NULL,
    "pfdump-plist-snap: [board] the faulting tiler ctx picks slot 0 and writes the snapshot ctx and table lines; equal spans "
    "write no now lines");
  KCHECK(N == 7u && KmdLogCount(Mark, "pfdump #7 plist snap") == 7u,
    "pfdump-plist-snap: [board] %lu line(s), logged %lu (want 7)", N, KmdLogCount(Mark, "pfdump #7 plist snap"));

  // 之后表 +0 与 +78 被改写、上下文的 completed_top 变了；第 1 槽是另一遍（别的上下文，高 32 位不对没有读表），
  // 第 2 槽正在写；出错的上下文之外另有一个找不到槽的
  M.Table[0] = 0x0000000000600240ull;
  M.Table[15] = 0u;
  M.Ctx[5] = 0x0000000000800200ull;
  PsnapSlotSet(&M, 1u, 2u, RKG_PFS_PSNAP_SKIPPED, 0x1FFFC6540ull, NULL);
  PsnapSlotSet(&M, 2u, 3u, RKG_PFS_PSNAP_WRITING, PSNAP_CTX, NULL);
  M.Sync[(RKG_PFS_PSNAP_SLOT0 + 2u * RKG_PFS_PSNAP_SLOT_BYTES) / 8u + RKG_PFS_PSNAP_CTX_WORD] = 0;   // 上下文只抄了一半
  Hdr[0] = ((ULONG64)3u << 32) | RKG_PFS_PSNAP_MAGIC;
  Hdr[1] = ((ULONG64)RKG_PFS_PSNAP_SLOTS << 32) | 3u;
  Set.N = 2u;
  Set.Va[1] = 0x1E3FA0140ull;
  Mark = KmdLogMark();
  N = RkgPfdPlistSnapLog(7u, PSNAP_SYNC, &Set, PsnapMemRead, &M);
  KCHECK(KmdLogFind(Mark, "pfdump #7 plist snap slot 0: seq 1 state read tiler ctx 1fffc6140 polygon_list 80000007e4680 "
                          "completed_top 600200 completed_bottom 600200 private 126; now: ctx 1 word(s) differ (mask 0020), "
                          "table 7e4680 2 word(s) differ (mask 8001)") != NULL &&
         KmdLogFind(Mark, "pfdump #7 plist snap slot 1: seq 2 state skipped tiler ctx 1fffc6540 polygon_list 80000007e4680 "
                          "completed_top 600200 completed_bottom 600200 private 126; now: ctx not mapped, table not read")
           != NULL &&
         KmdLogFind(Mark, "pfdump #7 plist snap slot 2: seq 3 state writing tiler ctx 1fffc6140 polygon_list 0 ") != NULL,
    "pfdump-plist-snap: the slot lines give the changed words as masks (completed_top is ctx word 5, table words 0 and 15), "
    "a skipped slot reads no table, a slot being written shows state writing");
  KCHECK(KmdLogFind(Mark, "pfdump #7 plist snap for tiler ctx 1fffc6140: slot 2 seq 3 state writing (2 slot(s) match, newest "
                          "taken)") != NULL &&
         KmdLogFind(Mark, "pfdump #7 plist snap slot 2 ctx 1fffc6140 +0 at fragment start: 0000000000000000 0437077f000000fe")
           != NULL &&
         KmdLogFind(Mark, "pfdump #7 plist snap slot 2 ctx 1fffc6140 +0 now: 00080000007e4680 0437077f000000fe 0000000000000000 "
                          "00000001fffdf000 00000001fffe0010 0000000000800200") != NULL &&
         KmdLogFind(Mark, "pfdump #7 plist snap slot 2 table") == NULL &&
         KmdLogFind(Mark, "pfdump #7 plist snap for tiler ctx 1e3fa0140: no slot (3 of 8 written)") != NULL,
    "pfdump-plist-snap: the newest matching slot is taken even while being written (its ctx differs, so the now lines "
    "follow; no table for it), an unknown tiler ctx finds no slot");
  KCHECK(N == 10u && KmdLogCount(Mark, "pfdump #7 plist snap") == 10u,
    "pfdump-plist-snap: %lu line(s), logged %lu (want 1 header + 3 slots + 1 pick + 2 + 2 now + 1 no slot = 10)", N,
    KmdLogCount(Mark, "pfdump #7 plist snap"));

  // 只留第 0 槽可挑：表与上下文都与快照不同，各多两行此刻的内容
  PsnapSlotSet(&M, 2u, 0u, 0u, 0u, NULL);
  M.Sync[(RKG_PFS_PSNAP_SLOT0 + 2u * RKG_PFS_PSNAP_SLOT_BYTES) / 8u + 1u] = 0;
  Set.N = 1u;
  Mark = KmdLogMark();
  N = RkgPfdPlistSnapLog(7u, PSNAP_SYNC, &Set, PsnapMemRead, &M);
  KCHECK(KmdLogFind(Mark, "pfdump #7 plist snap for tiler ctx 1fffc6140: slot 0 seq 1 state read (1 slot(s) match") != NULL &&
         KmdLogFind(Mark, "pfdump #7 plist snap slot 0 table 7e4680 +0 now: 0000000000600240 e400019a98032da2") != NULL &&
         KmdLogFind(Mark, "pfdump #7 plist snap slot 0 table 7e4680 +40 now: 3c00010463400000 e40001a298033232 "
                          "3c40010463400000 e40001a498033356 3c80010463400000 e40001a69803347a 3cc0010463400000 "
                          "0000000000000000") != NULL &&
         KmdLogFind(Mark, "pfdump #7 plist snap slot 0 ctx 1fffc6140 +0 now:") != NULL &&
         N == 12u && KmdLogCount(Mark, "pfdump #7 plist snap") == 12u,
    "pfdump-plist-snap: slot 0 with both spans changed writes the snapshot and the now lines of each (%lu line(s), want 12)",
    N);
  KmdCaseEnd();
}
