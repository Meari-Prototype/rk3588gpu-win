// vid_resring.c：视频作业的结果环（VID-ENG-JOB）——从 vdec.c 拆出。每个挂载结果环的视频上下文（编码、解码与 IEP2 的
//   上下文）各挂一个 16 项环形缓冲：判定之后、上报栅栏完成之前写一项（RkgVidEncResPut / RkgVidDecResPut /
//   RkgVidIepResPut，由引擎描述的 ResultPut 调），Escape 0xE0A / 0xE0B / 0xE0C 在 PASSIVE 按用户序号读
//   （RkgVidEncResGet / RkgVidDecResGet / RkgVidIepResGet）。上下文建立与销毁时挂环、摘环（RkgVidEncResAttach /
//   RkgVidEncResDetach，ddi.c 调）。EncRes.Lock 是叶子自旋锁：临界区只做链表查找、单条结果复制与游标推进。
//   依据见 docs\video\engine\jobs\design.md。
// 文档：VID-ENG-JOB
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "rk3588gpu.h"
#include "video.h"
#include "render.h"     // RKG_CONTEXT（Ctx->Device）/ RKG_PROCESS、RkgProcessFromHandle、RKG_POOL_TAG
#include "vid_priv.h"   // vdec 一族之间的原型（vidResContextSeq 等）；经它带入 video_eng.h

// ---- 视频作业的结果环（编码与解码共用链表、自旋锁与分配释放逻辑） ----------------------------------------------------
// 每个挂载结果环的视频上下文（单元 3、6、8 的编码上下文与单元 1、2、4、5 的解码上下文；单元 8 与编码共用提交私有数据）各挂一个 16 项环形缓冲，
//   在判定之后、上报栅栏完成之前写入结果，Escape 0xE0A / 0xE0B 在 PASSIVE_LEVEL 持 EncRes.Lock 按用户序号读取。
//   写入时同时核对上下文指针与创建时记录的进程 VM 序号（VmSeq），防止极端情况下池地址跨进程复用造成误写。
//   EncRes.Lock 为叶子自旋锁：临界区仅包含链表查找、单条结果复制与游标推进，不写日志、不分配释放内存。

// 出参判定值与驱动内部判定值逐项相等
C_ASSERT(RKGPU_VID_ENC_RD_DONE == RKG_VID_JOB_DONE);
C_ASSERT(RKGPU_VID_ENC_RD_FAIL == RKG_VID_JOB_FAIL);
C_ASSERT(RKGPU_VID_ENC_RD_TIMEOUT == RKG_VID_JOB_TIMEOUT);
C_ASSERT(RKGPU_VID_ENC_RD_FAULT == RKG_VID_JOB_FAULT);
C_ASSERT(RKGPU_VID_DEC_RD_DONE == RKG_VID_JOB_DONE);
C_ASSERT(RKGPU_VID_DEC_RD_FAIL == RKG_VID_JOB_FAIL);
C_ASSERT(RKGPU_VID_DEC_RD_TIMEOUT == RKG_VID_JOB_TIMEOUT);
C_ASSERT(RKGPU_VID_DEC_RD_FAULT == RKG_VID_JOB_FAULT);
// 编码与解码提交私有数据的用户序号均为 8 字节
C_ASSERT(RTL_FIELD_SIZE(RKG_VID_SUB_ENC_PRIV, UserSeq) == sizeof(ULONG64));
C_ASSERT(RTL_FIELD_SIZE(RKG_VID_SUB_DEC_PRIV, UserSeq) == sizeof(ULONG64));

// 初始化视频结果环仓库（首次创建视频上下文时由 RkgVidJobInit 在 PASSIVE_LEVEL 调用，幂等）。
VOID
RkgVidEncResInit (PGPU_DEVICE Dev)
{
  RKG_VID_ENC_RES_STORE *S = &Dev->Vid->EncRes;
  ULONG                  Spin;

  if (S->Ready != 0) {
    return;
  }
  if (InterlockedCompareExchange(&S->Init, 1, 0) == 0) {
    KeInitializeSpinLock(&S->Lock);
    S->NextSeq = 0ull;
    InitializeListHead(&S->Rings);
    InterlockedExchange(&S->Ready, 1);             // 发布：锁与链表头已完成初始化
    return;
  }
  Spin = 0ul;
  while ((S->Ready == 0) && (Spin < 100000ul)) {
    KeStallExecutionProcessor(10);
    Spin++;
  }
}

// 用途：在指定环类别中查找匹配上下文的结果环。
// 调用条件：≤ DISPATCH_LEVEL，调用方持有 EncRes.Lock。
// 返回值：匹配的结果环指针；类别不符、VM 序号不符、RingSeq 为 0 或不符、或未挂载时返回 NULL。
static RKG_VID_ENC_RES_RING *
vidResFind (RKG_VID_ENC_RES_STORE *S, PRKG_CONTEXT C, uint32_t WantKind, ULONG64 VmSeq, BOOLEAN CheckVm,
            ULONG64 RingSeq, BOOLEAN CheckSeq)
{
  PLIST_ENTRY L;

  if ((CheckSeq != FALSE) && (RingSeq == 0ull)) {
    return NULL;
  }
  for (L = S->Rings.Flink; L != &S->Rings; L = L->Flink) {
    RKG_VID_ENC_RES_RING *R = CONTAINING_RECORD(L, RKG_VID_ENC_RES_RING, Link);

    if (R->Ctx != (PVOID)C) {
      continue;
    }
    if (R->Kind != WantKind) {
      continue;
    }
    if ((CheckVm != FALSE) && (VmSeq != 0ull) && (R->VmSeq != 0ull) && (R->VmSeq != VmSeq)) {
      continue;
    }
    if ((CheckSeq != FALSE) && (R->RingSeq != RingSeq)) {
      continue;
    }
    return R;
  }
  return NULL;
}

// 用途：读取视频上下文当前挂载结果环的单调序号，供提交入口快照进作业。
// 调用条件：PASSIVE_LEVEL，内部获取 EncRes.Lock。
// 返回值：当前挂载环的非 0 RingSeq；未挂载或类别不符时返回 0。
ULONG64
vidResContextSeq (PGPU_DEVICE Dev, PRKG_CONTEXT Ctx, uint32_t Kind)
{
  RKG_VID_ENC_RES_STORE *S = &Dev->Vid->EncRes;
  RKG_VID_ENC_RES_RING  *R;
  KIRQL                  Irql;
  ULONG64                Seq = 0ull;

  if ((Ctx == NULL) || (S->Ready == 0)) {
    return 0ull;
  }
  KeAcquireSpinLock(&S->Lock, &Irql);
  R = vidResFind(S, Ctx, Kind, 0ull, FALSE, 0ull, FALSE);
  if (R != NULL) {
    Seq = R->RingSeq;
  }
  KeReleaseSpinLock(&S->Lock, Irql);
  return Seq;
}

// 单元号 → 结果环类别（ddi.c 建上下文与提交入口快照 RingSeq 两处共用同一映射）：单元 8 是 IEP2 的，
//   解码单元（1、2、4、5）是解码的，其余（编码 3、6）是编码的。
uint32_t
RkgVidResKindOfUnit (uint32_t Unit)
{
  if (RkgpuVidIsIepUnit(Unit) != 0u) {
    return RKG_VID_RES_KIND_IEP2;
  }
  return (RkgpuVidIsDecUnit(Unit) != 0u) ? RKG_VID_RES_KIND_DEC : RKG_VID_RES_KIND_ENC;
}

// 用途：为视频上下文分配并挂载 16 项结果环，分配全设备单调非 0 序号。
// 调用条件：PASSIVE_LEVEL，创建上下文时在 RkgVidJobInit 之后调用。
// 返回值：STATUS_SUCCESS；参数无效返回 STATUS_INVALID_PARAMETER；分配失败返回 STATUS_NO_MEMORY。
NTSTATUS
RkgVidEncResAttach (PGPU_DEVICE Dev, PRKG_CONTEXT Ctx, uint32_t Kind)
{
  RKG_VID_ENC_RES_STORE *S = &Dev->Vid->EncRes;
  RKG_VID_ENC_RES_RING  *R;
  PRKG_PROCESS           P;
  ULONG64                Seq;
  KIRQL                  Irql;

  if ((Ctx == NULL) || (S->Ready == 0)) {
    return STATUS_INVALID_PARAMETER;
  }
  R = (RKG_VID_ENC_RES_RING *)ExAllocatePool2(POOL_FLAG_NON_PAGED, sizeof(*R), RKG_POOL_TAG);
  if (R == NULL) {
    return STATUS_NO_MEMORY;
  }
  P = (Ctx->Device != NULL) ? RkgProcessFromHandle(Ctx->Device->hKmdProcess) : NULL;
  R->Ctx = (PVOID)Ctx;                             /* ExAllocatePool2 已清零：Head、Count 与各项均为 0 */
  R->VmSeq = ((P != NULL) && (P->Vm != NULL)) ? P->Vm->Seq : 0ull;
  R->Kind = Kind;
  KeAcquireSpinLock(&S->Lock, &Irql);
  Seq = ++S->NextSeq;
  if (Seq == 0ull) {
    Seq = ++S->NextSeq;
  }
  R->RingSeq = Seq;
  InsertTailList(&S->Rings, &R->Link);
  KeReleaseSpinLock(&S->Lock, Irql);
  InterlockedIncrement(&S->Attached);
  return STATUS_SUCCESS;
}

// 用途：上下文销毁时摘除并释放其挂载的结果环。
// 调用条件：PASSIVE_LEVEL，释放上下文池块之前调用；内部获取 EncRes.Lock。
// 返回值：无（未挂结果环时为空操作）。
VOID
RkgVidEncResDetach (PGPU_DEVICE Dev, PRKG_CONTEXT Ctx)
{
  RKG_VID_ENC_RES_STORE *S = &Dev->Vid->EncRes;
  RKG_VID_ENC_RES_RING  *R = NULL;
  PLIST_ENTRY            L;
  KIRQL                  Irql;

  if ((Ctx == NULL) || (S->Ready == 0)) {
    return;
  }
  KeAcquireSpinLock(&S->Lock, &Irql);
  for (L = S->Rings.Flink; L != &S->Rings; L = L->Flink) {
    RKG_VID_ENC_RES_RING *Cur = CONTAINING_RECORD(L, RKG_VID_ENC_RES_RING, Link);

    if (Cur->Ctx == (PVOID)Ctx) {
      R = Cur;
      RemoveEntryList(&R->Link);
      break;
    }
  }
  KeReleaseSpinLock(&S->Lock, Irql);
  if (R != NULL) {
    InterlockedIncrement(&S->Detached);
    ExFreePoolWithTag(R, RKG_POOL_TAG);
  }
}

// 锁外公共计数：记录结果环未挂载或上下文已销毁重建导致丢弃的次数，并在首次出现时写出原因日志（≤ DISPATCH_LEVEL）。
static VOID
vidResLogDropIfMissing (RKG_VID_ENC_RES_STORE *S, PRKG_CONTEXT Ctx, uint32_t Fence, ULONG64 UserSeq, uint32_t Verdict,
                        PCSTR KindName, BOOLEAN FoundRing)
{
  LONG Nth;

  if (FoundRing != FALSE) {
    return;
  }
  Nth = InterlockedIncrement(&S->Drops);
  if (InterlockedCompareExchange(&S->DropsShown, 1, 0) == 0) {
    GpuLog('W', "vdec: %s result of fence %u seq %llu (verdict %u) is not kept: context %p has no matching result "
           "ring; later ones are only counted #%ld", KindName, Fence, UserSeq, Verdict, Ctx, Nth);
  }
}

// 用途：将一项编码结果写入所属编码上下文的结果环。
// 调用条件：≤ DISPATCH_LEVEL，内部获取 EncRes.Lock。
// 返回值：无。
VOID
RkgVidEncResPut (PGPU_DEVICE Dev, PRKG_CONTEXT Ctx, ULONG64 VmSeq, ULONG64 RingSeq, ULONG64 UserSeq,
                 const rkgpu_video_enc_result *Item)
{
  RKG_VID_ENC_RES_STORE *S = &Dev->Vid->EncRes;
  RKG_VID_ENC_RES_RING  *R;
  KIRQL                  Irql;
  uint32_t               Over;

  if ((Ctx == NULL) || (Item == NULL) || (S->Ready == 0)) {
    return;
  }
  KeAcquireSpinLock(&S->Lock, &Irql);
  R = vidResFind(S, Ctx, RKG_VID_RES_KIND_ENC, VmSeq, TRUE, RingSeq, TRUE);
  if (R != NULL) {
    Over = RkgpuVencResultRingPut(R->u.Ent, &R->Head, &R->Count, (uint64_t)UserSeq, Item);
    InterlockedIncrement(&S->Put);
    if (Over != 0u) {
      InterlockedIncrement(&S->Overwrites);
    }
  }
  KeReleaseSpinLock(&S->Lock, Irql);
  vidResLogDropIfMissing(S, Ctx, Item->Fence, UserSeq, Item->Verdict, "encode", (R != NULL) ? TRUE : FALSE);
}

// 用途：按编码上下文与用户序号查询一项编码结果（Escape 0xE0A）。
//   当 DxgkDdiEscape 传入的 pPrivateDriverData 位于分页池时，在 DISPATCH_LEVEL 写入 Out 会触发缺页蓝屏。
//   因此，持自旋锁期间仅复制到栈上临时结构 Tmp，释放自旋锁回到 PASSIVE_LEVEL 后再写入 Out。
// 调用条件：PASSIVE_LEVEL，内部获取 EncRes.Lock。
// 返回值：1 表示命中并填写 Out，0 表示未找到。
uint32_t
RkgVidEncResGet (PGPU_DEVICE Dev, PRKG_CONTEXT Ctx, ULONG64 UserSeq, rkgpu_video_enc_result *Out)
{
  RKG_VID_ENC_RES_STORE *S = &Dev->Vid->EncRes;
  RKG_VID_ENC_RES_RING  *R;
  rkgpu_video_enc_result Tmp;
  KIRQL                  Irql;
  uint32_t               Found = 0u;

  if ((Ctx == NULL) || (Out == NULL) || (S->Ready == 0)) {
    return 0u;
  }
  RtlZeroMemory(&Tmp, sizeof(Tmp));
  KeAcquireSpinLock(&S->Lock, &Irql);
  R = vidResFind(S, Ctx, RKG_VID_RES_KIND_ENC, 0ull, FALSE, 0ull, FALSE);
  if (R != NULL) {
    Found = RkgpuVencResultRingFind(R->u.Ent, R->Head, R->Count, (uint64_t)UserSeq, &Tmp);
  }
  KeReleaseSpinLock(&S->Lock, Irql);
  if (Found != 0u) {
    *Out = Tmp;
  }
  return Found;
}

// 用途：将一项解码结果写入所属解码上下文的结果环。
// 调用条件：≤ DISPATCH_LEVEL，内部获取 EncRes.Lock。
// 返回值：无。
VOID
RkgVidDecResPut (PGPU_DEVICE Dev, PRKG_CONTEXT Ctx, ULONG64 VmSeq, ULONG64 RingSeq, ULONG64 UserSeq,
                 const rkgpu_video_dec_result *Item)
{
  RKG_VID_ENC_RES_STORE *S = &Dev->Vid->EncRes;
  RKG_VID_ENC_RES_RING  *R;
  KIRQL                  Irql;
  uint32_t               Over;

  if ((Ctx == NULL) || (Item == NULL) || (S->Ready == 0)) {
    return;
  }
  KeAcquireSpinLock(&S->Lock, &Irql);
  R = vidResFind(S, Ctx, RKG_VID_RES_KIND_DEC, VmSeq, TRUE, RingSeq, TRUE);
  if (R != NULL) {
    Over = RkgpuVdecResultRingPut(R->u.Dec, &R->Head, &R->Count, (uint64_t)UserSeq, Item);
    InterlockedIncrement(&S->Put);
    if (Over != 0u) {
      InterlockedIncrement(&S->Overwrites);
    }
  }
  KeReleaseSpinLock(&S->Lock, Irql);
  vidResLogDropIfMissing(S, Ctx, Item->Fence, UserSeq, Item->Verdict, "decode", (R != NULL) ? TRUE : FALSE);
}

// 用途：按解码上下文与用户序号查询一项解码结果（Escape 0xE0B）。
//   当 DxgkDdiEscape 传入的 pPrivateDriverData 位于分页池时，在 DISPATCH_LEVEL 写入 Out 会触发缺页蓝屏。
//   因此，持自旋锁期间仅复制到栈上临时结构 Tmp，释放自旋锁回到 PASSIVE_LEVEL 后再写入 Out 或置 Out->Found = 0。
// 调用条件：PASSIVE_LEVEL，内部获取 EncRes.Lock。
// 返回值：1 表示命中并填写 Out，0 表示未找到。
uint32_t
RkgVidDecResGet (PGPU_DEVICE Dev, PRKG_CONTEXT Ctx, ULONG64 UserSeq, rkgpu_video_dec_result *Out)
{
  RKG_VID_ENC_RES_STORE *S = &Dev->Vid->EncRes;
  RKG_VID_ENC_RES_RING  *R;
  rkgpu_video_dec_result Tmp;
  KIRQL                  Irql;
  uint32_t               Found = 0u;

  if (Out == NULL) {
    return 0u;
  }
  if ((Ctx == NULL) || (S->Ready == 0)) {
    Out->Found = 0u;
    return 0u;
  }
  RtlZeroMemory(&Tmp, sizeof(Tmp));
  KeAcquireSpinLock(&S->Lock, &Irql);
  R = vidResFind(S, Ctx, RKG_VID_RES_KIND_DEC, 0ull, FALSE, 0ull, FALSE);
  if (R != NULL) {
    Found = RkgpuVdecResultRingFind(R->u.Dec, R->Head, R->Count, (uint64_t)UserSeq, &Tmp);
  }
  KeReleaseSpinLock(&S->Lock, Irql);
  if (Found != 0u) {
    *Out = Tmp;
  } else {
    Out->Found = 0u;
  }
  return Found;
}

// 用途：将一项 IEP2 检测结果写入所属 IEP2 上下文的结果环。
// 调用条件：≤ DISPATCH_LEVEL，内部获取 EncRes.Lock。
// 返回值：无。
VOID
RkgVidIepResPut (PGPU_DEVICE Dev, PRKG_CONTEXT Ctx, ULONG64 VmSeq, ULONG64 RingSeq, ULONG64 UserSeq,
                 const rkgpu_video_iep_result *Item)
{
  RKG_VID_ENC_RES_STORE *S = &Dev->Vid->EncRes;
  RKG_VID_ENC_RES_RING  *R;
  KIRQL                  Irql;
  uint32_t               Over;

  if ((Ctx == NULL) || (Item == NULL) || (S->Ready == 0)) {
    return;
  }
  KeAcquireSpinLock(&S->Lock, &Irql);
  R = vidResFind(S, Ctx, RKG_VID_RES_KIND_IEP2, VmSeq, TRUE, RingSeq, TRUE);
  if (R != NULL) {
    Over = RkgpuViepResultRingPut(R->u.Iep, &R->Head, &R->Count, (uint64_t)UserSeq, Item);
    InterlockedIncrement(&S->Put);
    if (Over != 0u) {
      InterlockedIncrement(&S->Overwrites);
    }
  }
  KeReleaseSpinLock(&S->Lock, Irql);
  vidResLogDropIfMissing(S, Ctx, Item->Fence, UserSeq, Item->Verdict, "iep2", (R != NULL) ? TRUE : FALSE);
}

// 用途：按 IEP2 上下文与用户序号查询一项检测结果（Escape 0xE0C）。
//   当 DxgkDdiEscape 传入的 pPrivateDriverData 位于分页池时，在 DISPATCH_LEVEL 写入 Out 会触发缺页蓝屏。
//   因此，持自旋锁期间仅复制到栈上临时结构 Tmp，释放自旋锁回到 PASSIVE_LEVEL 后再写入 Out。
// 调用条件：PASSIVE_LEVEL，内部获取 EncRes.Lock。
// 返回值：1 表示命中并填写 Out，0 表示未找到（Out 不动）。
uint32_t
RkgVidIepResGet (PGPU_DEVICE Dev, PRKG_CONTEXT Ctx, ULONG64 UserSeq, rkgpu_video_iep_result *Out)
{
  RKG_VID_ENC_RES_STORE *S = &Dev->Vid->EncRes;
  RKG_VID_ENC_RES_RING  *R;
  rkgpu_video_iep_result Tmp;
  KIRQL                  Irql;
  uint32_t               Found = 0u;

  if ((Ctx == NULL) || (Out == NULL) || (S->Ready == 0)) {
    return 0u;
  }
  RtlZeroMemory(&Tmp, sizeof(Tmp));
  KeAcquireSpinLock(&S->Lock, &Irql);
  R = vidResFind(S, Ctx, RKG_VID_RES_KIND_IEP2, 0ull, FALSE, 0ull, FALSE);
  if (R != NULL) {
    Found = RkgpuViepResultRingFind(R->u.Iep, R->Head, R->Count, (uint64_t)UserSeq, &Tmp);
  }
  KeReleaseSpinLock(&S->Lock, Irql);
  if (Found != 0u) {
    *Out = Tmp;
  }
  return Found;
}
