// pfscene_calc.c：页错误与 CS 致命错误现场诊断的纯函数（映射变更表、MOVE48 目标、时间戳链与节点邻近的行）。
// 文档：KMD-RCV-PF
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 本文件不包含 rk3588gpu.h / ntddk.h，内核与主机单测 test/hosttest_sched.c 编同一份。规则见 pfscene.h。
#include "pfscene.h"

uint32_t
RkgPfsHistPush (RKG_PFS_HIST *H, const RKG_PFS_HIST_REC *R)
{
  uint32_t At = H->Next % RKG_PFS_HIST_LEN;

  H->Rec[At] = *R;
  H->Next = (At + 1u) % RKG_PFS_HIST_LEN;
  if (H->Count < RKG_PFS_HIST_LEN) {
    H->Count++;
  }
  H->Total++;
  return At;
}

int32_t
RkgPfsHistNewest (const RKG_PFS_HIST *H)
{
  if (H->Count == 0u) {
    return -1;
  }
  return (int32_t)((H->Next + RKG_PFS_HIST_LEN - 1u) % RKG_PFS_HIST_LEN);
}

int32_t
RkgPfsHistOldest (const RKG_PFS_HIST *H)
{
  if (H->Count == 0u) {
    return -1;
  }
  // 没写满时最旧的是第 0 条；写满之后是下一条要覆盖的那一条
  return (int32_t)((H->Count < RKG_PFS_HIST_LEN) ? 0u : H->Next % RKG_PFS_HIST_LEN);
}

uint32_t
RkgPfsUnmapPush (RKG_PFS_UNMAPS *U, const RKG_PFS_HIST_REC *R)
{
  uint32_t At = U->Next % RKG_PFS_UNMAP_LEN;

  if (R->Unmap != 1u) {
    return RKG_PFS_UNMAP_LEN;
  }
  U->Rec[At] = *R;
  U->Next = (At + 1u) % RKG_PFS_UNMAP_LEN;
  if (U->Count < RKG_PFS_UNMAP_LEN) {
    U->Count++;
  }
  U->Total++;
  return At;
}

int32_t
RkgPfsUnmapOldest (const RKG_PFS_UNMAPS *U)
{
  if (U->Count == 0u) {
    return -1;
  }
  return (int32_t)((U->Count < RKG_PFS_UNMAP_LEN) ? 0u : U->Next % RKG_PFS_UNMAP_LEN);
}

int32_t
RkgPfsUnmapFind (const RKG_PFS_UNMAPS *U, uint64_t Va)
{
  uint32_t Count = (U->Count < RKG_PFS_UNMAP_LEN) ? U->Count : RKG_PFS_UNMAP_LEN;
  uint32_t K;

  for (K = 0u; K < Count; K++) {
    uint32_t                At = (U->Next + RKG_PFS_UNMAP_LEN - 1u - K) % RKG_PFS_UNMAP_LEN;   // 从最新往旧
    const RKG_PFS_HIST_REC *R = &U->Rec[At];

    if (Va >= R->Va && Va < R->End) {
      return (int32_t)At;
    }
  }
  return -1;
}

void
RkgPfsHistFind (const RKG_PFS_HIST *H, uint64_t Va, int32_t *Latest, int32_t *LastUnmap)
{
  uint32_t Count = (H->Count < RKG_PFS_HIST_LEN) ? H->Count : RKG_PFS_HIST_LEN;
  uint32_t K;

  *Latest = -1;
  *LastUnmap = -1;
  for (K = 0u; K < Count; K++) {
    uint32_t                At = (H->Next + RKG_PFS_HIST_LEN - 1u - K) % RKG_PFS_HIST_LEN;   // 从最新往旧
    const RKG_PFS_HIST_REC *R = &H->Rec[At];

    if (Va < R->Va || Va >= R->End) {
      continue;
    }
    if (*Latest < 0) {
      *Latest = (int32_t)At;
    }
    if (R->Unmap != 0u) {
      *LastUnmap = (int32_t)At;
      return;                                        // 最近一次解除不早于最新一条，两项都已定
    }
  }
}

uint32_t
RkgPfsMov48Targets (const uint64_t *Words, uint32_t N, uint32_t Src, RKG_PFS_TARGET *Out, uint32_t Have, uint32_t Max)
{
  uint32_t I;
  uint32_t K;

  for (I = 0u; I < N && Have < Max; I++) {
    uint64_t W = Words[I];
    uint64_t Imm = W & 0xFFFFFFFFFFFFull;
    int      Dup = 0;

    if ((uint32_t)(W >> 56) != RKG_PFS_MOV48_OP || Imm < RKG_PFS_MOV48_MIN) {
      continue;
    }
    for (K = 0u; K < Have; K++) {
      if (Out[K].Va == Imm) {
        Dup = 1;
        break;
      }
    }
    if (Dup) {
      continue;
    }
    Out[Have].Va = Imm;
    Out[Have].Reg = (uint32_t)((W >> 48) & 0xFFu);
    Out[Have].Word = I;
    Out[Have].Src = Src;
    Out[Have].Reserved = 0u;
    Have++;
  }
  return Have;
}

int
RkgPfsIsCtxTarget (const RKG_PFS_TARGET *T)
{
  return (T->Src == RKG_PFS_SRC_INIT && T->Reg == RKG_PFS_CTX_REG) ? 1 : 0;
}

int32_t
RkgPfsFindCtx (const RKG_PFS_TARGET *T, uint32_t N)
{
  uint32_t I;

  for (I = 0u; I < N; I++) {
    if (RkgPfsIsCtxTarget(&T[I])) {
      return (int32_t)I;
    }
  }
  return -1;
}

void
RkgPfsCtxChains (const uint64_t *Ctx, RKG_PFS_CHAIN *Ts, RKG_PFS_CHAIN *TsDone)
{
  Ts->Head = Ctx[RKG_PFS_CTX_TS / 8u];
  Ts->Tail = Ctx[RKG_PFS_CTX_TS / 8u + 1u];
  TsDone->Head = Ctx[RKG_PFS_CTX_TS_DONE / 8u];
  TsDone->Tail = Ctx[RKG_PFS_CTX_TS_DONE / 8u + 1u];
}

uint32_t
RkgPfsChainWalk (uint64_t Head, RKG_PFS_READ Read, void *Arg, RKG_PFS_NODE *Out, uint32_t Max, uint32_t *Stop,
                 uint64_t *StopVa)
{
  uint64_t Va = Head;
  uint32_t N = 0u;
  uint32_t K;

  *Stop = RKG_PFS_WALK_END;
  *StopVa = 0u;
  while (Va != 0u) {
    for (K = 0u; K < N; K++) {
      if (Out[K].Va == Va) {
        *Stop = RKG_PFS_WALK_LOOP;
        *StopVa = Va;
        return N;
      }
    }
    if (N >= Max) {
      *Stop = RKG_PFS_WALK_LIMIT;
      *StopVa = Va;
      return N;
    }
    // 物理读要求 8 字节对齐；不对齐的 next 不是 PanVK 写的节点地址，与读不到同样处理
    if ((Va & 7u) != 0u || Read(Arg, Va, Out[N].W, RKG_PFS_NODE_WORDS) != RKG_PFS_NODE_WORDS) {
      *Stop = RKG_PFS_WALK_UNMAPPED;
      *StopVa = Va;
      return N;
    }
    Out[N].Va = Va;
    Va = Out[N].W[0];
    N++;
  }
  return N;
}

// 把一行加进 Lines[0..Have)（已有就不加），返回新的行数；满了不加。
static uint32_t
RkgPfsLineAdd (uint64_t Line, uint64_t *Lines, uint32_t Have, uint32_t Max)
{
  uint32_t K;

  for (K = 0u; K < Have; K++) {
    if (Lines[K] == Line) {
      return Have;
    }
  }
  if (Have >= Max) {
    return Have;
  }
  Lines[Have] = Line;
  return Have + 1u;
}

uint32_t
RkgPfsNodeLines (uint64_t Va, uint32_t Bytes, uint64_t *Lines, uint32_t Have, uint32_t Max)
{
  uint64_t Mask = ~(uint64_t)(RKG_PFS_LINE_BYTES - 1u);
  uint64_t First = Va & Mask;
  uint64_t Last = (Va + (Bytes != 0u ? Bytes - 1u : 0u)) & Mask;
  uint64_t L;

  if (First >= RKG_PFS_LINE_BYTES) {
    First -= RKG_PFS_LINE_BYTES;
  }
  for (L = First; L <= Last; L += RKG_PFS_LINE_BYTES) {
    Have = RkgPfsLineAdd(L, Lines, Have, Max);
  }
  return Have;
}

uint32_t
RkgPfsTargetLines (const RKG_PFS_TARGET *T, uint32_t N, uint64_t *Lines, uint32_t Max)
{
  uint64_t Mask = ~(uint64_t)(RKG_PFS_LINE_BYTES - 1u);
  uint32_t Have = 0u;
  uint32_t I;

  for (I = 0u; I < N; I++) {
    Have = RkgPfsLineAdd(T[I].Va & Mask, Lines, Have, Max);
    Have = RkgPfsLineAdd((T[I].Va & Mask) + RKG_PFS_LINE_BYTES, Lines, Have, Max);
  }
  return Have;
}

// ---- PanVK 片元一侧的诊断记录（位置与字段见 pfscene.h） ----

uint64_t
RkgPfsFragDiagVa (uint64_t Syncobjs)
{
  if ((Syncobjs & 7u) != 0u || Syncobjs < RKG_PFS_MOV48_MIN) {
    return 0u;
  }
  return Syncobjs + RKG_PFS_SYNC_FRAG_DIAG;
}

void
RkgPfsFragDiagDecode (const uint64_t *Line, RKG_PFS_FRAG_DIAG *D)
{
  D->VtPasses = (uint32_t)Line[0];
  D->FragPasses = (uint32_t)(Line[0] >> 32);
  D->WaitPoint = Line[1];
  D->VtSeqno = Line[2];
  D->FragTiledPasses = (uint32_t)Line[3];
  D->Reserved = 0u;
}

// ---- PanVK 片元作业开始时的快照环（位置与字段见 pfscene.h） ----

uint64_t
RkgPfsPsnapVa (uint64_t Syncobjs)
{
  if (RkgPfsFragDiagVa(Syncobjs) == 0u) {
    return 0u;
  }
  return Syncobjs + RKG_PFS_SYNC_PSNAP;
}

uint64_t
RkgPfsPsnapSlotVa (uint64_t Syncobjs, uint32_t Slot)
{
  if (RkgPfsFragDiagVa(Syncobjs) == 0u || Slot >= RKG_PFS_PSNAP_SLOTS) {
    return 0u;
  }
  return Syncobjs + RKG_PFS_PSNAP_SLOT0 + (uint64_t)Slot * RKG_PFS_PSNAP_SLOT_BYTES;
}

uint32_t
RkgPfsPsnapHdrDecode (const uint64_t *Line, RKG_PFS_PSNAP_HDR *H)
{
  H->Magic = (uint32_t)Line[0];
  H->Count = (uint32_t)(Line[0] >> 32);
  H->Next = (uint32_t)Line[1];
  H->Slots = (uint32_t)(Line[1] >> 32);
  H->SlotBytes = (uint32_t)Line[2];
  return (H->Magic == RKG_PFS_PSNAP_MAGIC && H->Slots == RKG_PFS_PSNAP_SLOTS && H->SlotBytes == RKG_PFS_PSNAP_SLOT_BYTES)
           ? 1u : 0u;
}

void
RkgPfsPsnapSlotDecode (const uint64_t *W, RKG_PFS_PSNAP_SLOT *S)
{
  S->Seq = (uint32_t)W[0];
  S->State = (uint32_t)(W[0] >> 32);
  S->TilerCtx = W[1];
  S->PolygonList = W[RKG_PFS_PSNAP_CTX_WORD];
  S->TableVa = (S->State == RKG_PFS_PSNAP_READ) ? (uint64_t)(uint32_t)S->PolygonList : 0u;
}

const char *
RkgPfsPsnapStateName (uint32_t State)
{
  switch (State) {
  case RKG_PFS_PSNAP_NO_LIST:
    return "no list";
  case RKG_PFS_PSNAP_READ:
    return "read";
  case RKG_PFS_PSNAP_SKIPPED:
    return "skipped";
  case RKG_PFS_PSNAP_WRITING:
    return "writing";
  default:
    return "?";
  }
}

uint32_t
RkgPfsWordsDiffMask (const uint64_t *A, const uint64_t *B, uint32_t N)
{
  uint32_t M = 0u;
  uint32_t I;

  for (I = 0u; I < N && I < 32u; I++) {
    if (A[I] != B[I]) {
      M |= 1u << I;
    }
  }
  return M;
}

uint32_t
RkgPfsBitCount (uint32_t M)
{
  uint32_t N = 0u;

  for (; M != 0u; M &= M - 1u) {
    N++;
  }
  return N;
}

uint32_t
RkgPfsPsnapPick (const RKG_PFS_PSNAP_SLOT *S, uint32_t N, uint64_t Ctx, uint32_t *Matches)
{
  uint32_t Best = N;
  uint32_t I;

  *Matches = 0u;
  for (I = 0u; I < N; I++) {
    if (S[I].Seq == 0u || S[I].TilerCtx != Ctx) {
      continue;
    }
    (*Matches)++;
    if (Best == N || S[I].Seq > S[Best].Seq) {
      Best = I;
    }
  }
  return Best;
}

uint32_t
RkgPfsCtxSetAdd (RKG_PFS_CTX_SET *Set, uint64_t Va)
{
  uint32_t I;

  if (Va == 0u) {
    return Set->N;
  }
  for (I = 0u; I < Set->N; I++) {
    if (Set->Va[I] == Va) {
      return Set->N;
    }
  }
  if (Set->N < RKG_PFS_PSNAP_CTX_MAX) {
    Set->Va[Set->N++] = Va;
  }
  return Set->N;
}

// ---- 一遍渲染的平铺器上下文（字段位置的出处见 pfscene.h） ----

uint32_t
RkgPfsTilerSrcReg (uint32_t Cs)
{
  if (Cs == RKG_PFS_CS_VT) {
    return RKG_PFS_TILER_CTX_REG;
  }
  if (Cs == RKG_PFS_CS_FRAG) {
    return RKG_PFS_FBD_PTR_REG;
  }
  return 0u;                                         // 计算子队列没有平铺器上下文
}

uint32_t
RkgPfsMov48RegTargets (const uint64_t *Words, uint32_t N, uint32_t Reg, RKG_PFS_TARGET *Out, uint32_t Max, uint32_t *Dropped)
{
  uint32_t Have = 0u;
  uint32_t I;
  uint32_t K;

  *Dropped = 0u;
  for (I = 0u; I < N; I++) {
    uint64_t W = Words[I];
    uint64_t Imm = W & 0xFFFFFFFFFFFFull;
    int      Dup = 0;

    if ((uint32_t)(W >> 56) != RKG_PFS_MOV48_OP || (uint32_t)((W >> 48) & 0xFFu) != Reg || Imm < RKG_PFS_MOV48_MIN) {
      continue;
    }
    for (K = 0u; K < Have; K++) {
      if (Out[K].Va == Imm) {
        Dup = 1;
        break;
      }
    }
    if (Dup) {
      continue;
    }
    if (Have >= Max) {
      (*Dropped)++;
      continue;
    }
    Out[Have].Va = Imm;
    Out[Have].Reg = Reg;
    Out[Have].Word = I;
    Out[Have].Src = RKG_PFS_SRC_STREAM;
    Out[Have].Reserved = 0u;
    Have++;
  }
  return Have;
}

uint64_t
RkgPfsFbdVa (uint64_t Ptr)
{
  return Ptr & ~RKG_PFS_FBD_FLAG_BITS;
}

void
RkgPfsTilerCtxDecode (const uint64_t *Line, RKG_PFS_TILER_CTX *D)
{
  uint32_t W2 = (uint32_t)Line[1];
  uint32_t W3 = (uint32_t)(Line[1] >> 32);
  uint32_t W4 = (uint32_t)Line[2];
  uint32_t Off = (W4 >> 8) & 0x1FFu;                 // 9 位有符号

  D->PolygonList = Line[0];
  D->PolygonListVa = Line[0] & RKG_PFS_VA_MASK;
  D->PolygonListHigh = (uint32_t)(Line[0] >> 48);
  D->HierMask = W2 & 0x1FFFu;
  D->SamplePattern = (W2 >> 13) & 7u;
  D->FbWidth = (W3 & 0xFFFFu) + 1u;
  D->FbHeight = (W3 >> 16) + 1u;
  D->LayerCount = (W4 & 0xFFu) + 1u;
  D->LayerOffset = (Off & 0x100u) ? (int32_t)Off - 0x200 : (int32_t)Off;
  D->Heap = Line[3];
  D->GeomBufSize = ((uint32_t)Line[4] & 0xFFFu) << 12;
  D->GeomBuf = Line[4] & ~0xFFFull;
  D->CompletedTop = Line[5];
  D->CompletedBottom = Line[6];
}

void
RkgPfsHeapDescDecode (const uint64_t *W, RKG_PFS_HEAP_DESC *H)
{
  H->Size = (uint32_t)(W[0] >> 32);                  // 字 1
  H->Base = W[1];                                    // 字 2～3
  H->Bottom = W[2];                                  // 字 4～5
  H->Top = W[3];                                     // 字 6～7
  H->Reserved = 0u;
}

uint32_t
RkgPfsChunkSpan (uint64_t Enc, uint64_t *Base, uint64_t *Size)
{
  uint64_t B = Enc & RKG_PFS_VA_MASK & ~0xFFFull;
  uint64_t S = (Enc & 0xFFFull) << 12;

  if (B == 0u || S == 0u) {
    *Base = 0u;
    *Size = 0u;
    return 0u;
  }
  *Base = B;
  *Size = S;
  return 1u;
}

uint64_t
RkgPfsPlistScanEnd (const RKG_PFS_TILER_CTX *D, uint32_t *How, uint64_t *ChunkBase)
{
  const uint64_t Enc[2] = { D->CompletedTop, D->CompletedBottom };
  const uint64_t Va = D->PolygonListVa;
  uint32_t       k;

  *How = RKG_PFS_PLIST_END_CAP;
  *ChunkBase = 0u;
  if (Va == 0u) {
    return 0u;
  }
  for (k = 0u; k < 2u; k++) {
    uint64_t B;
    uint64_t S;

    if (RkgPfsChunkSpan(Enc[k], &B, &S) && Va >= B && Va - B < S && B + S - Va <= RKG_PFS_PLIST_SCAN_MAX) {
      *How = (k == 0u) ? RKG_PFS_PLIST_END_TOP : RKG_PFS_PLIST_END_BOTTOM;
      *ChunkBase = B;
      return B + S;
    }
  }
  return Va + RKG_PFS_PLIST_SCAN_MAX;
}

void
RkgPfsPlistScanAdd (RKG_PFS_PLIST_SCAN *S, const RKG_PFS_TILER_CTX *D, const RKG_PFS_HEAP_DESC *H, const uint64_t *W,
                    uint32_t N, uint32_t Off)
{
  uint64_t B[2];
  uint64_t Sz[2];
  uint64_t CurB = (H != 0) ? H->Base & RKG_PFS_VA_MASK : 0u;
  uint64_t CurSz = (H != 0 && CurB != 0u) ? H->Size : 0u;
  uint32_t i;

  (void)RkgPfsChunkSpan(D->CompletedTop, &B[0], &Sz[0]);
  (void)RkgPfsChunkSpan(D->CompletedBottom, &B[1], &Sz[1]);
  for (i = 0u; i < N; i++) {
    uint64_t Va = W[i] & RKG_PFS_VA_MASK;

    if (W[i] == 0u) {
      S->Zero++;
    } else if ((Sz[0] != 0u && Va >= B[0] && Va - B[0] < Sz[0]) || (Sz[1] != 0u && Va >= B[1] && Va - B[1] < Sz[1])) {
      S->InPass++;
    } else if (CurSz != 0u && Va >= CurB && Va - CurB < CurSz) {
      S->InCurrent++;
    } else {
      if (S->Shown < RKG_PFS_PLIST_OTHER_MAX) {
        S->OtherOff[S->Shown] = Off + i * 8u;
        S->OtherVal[S->Shown] = W[i];
        S->Shown++;
      }
      S->Other++;
    }
  }
}

// ---- 出错地址的来源（掩码的依据见 pfscene.h） ----

int
RkgPfsPlrPtrMatch (uint64_t Word, uint64_t FaultVa)
{
  uint64_t Fa = FaultVa & RKG_PFS_PLR_PTR_MASK;

  return (Fa != 0u && (Word & RKG_PFS_PLR_PTR_MASK) == Fa) ? 1 : 0;
}

void
RkgPfsPlistSrcAdd (RKG_PFS_PLIST_SRC *S, uint64_t FaultVa, const uint64_t *W, uint32_t N, uint64_t Va)
{
  uint64_t Fa = FaultVa & RKG_PFS_VA_MASK;
  uint32_t i;

  for (i = 0u; i < N; i++) {
    uint64_t At = Va + (uint64_t)i * 8u;
    uint64_t Wa = W[i] & RKG_PFS_VA_MASK;
    uint64_t Dist;

    if (RkgPfsPlrPtrMatch(W[i], FaultVa)) {
      if (S->Shown < RKG_PFS_PLIST_SRC_MAX) {
        S->HitVa[S->Shown] = At;
        S->HitVal[S->Shown] = W[i];
        S->Shown++;
      }
      S->Hits++;
    }
    if (Wa == 0u) {
      continue;
    }
    Dist = (Wa >= Fa) ? Wa - Fa : Fa - Wa;
    if (S->NearVa == 0u || Dist < S->NearDist) {
      S->NearVa = At;
      S->NearVal = W[i];
      S->NearDist = Dist;
    }
  }
}

// 块 B 已在 Base[0..N) 里时返回 1。
static int
RkgPfsChunkListed (const uint64_t *Base, uint32_t N, uint64_t B)
{
  uint32_t k;

  for (k = 0u; k < N; k++) {
    if (Base[k] == B) {
      return 1;
    }
  }
  return 0;
}

uint32_t
RkgPfsPassChunks (const RKG_PFS_TILER_CTX *D, const RKG_PFS_HEAP_DESC *H, RKG_PFS_READ Read, void *Arg, uint64_t *Base,
                  uint64_t *Size, uint32_t Max)
{
  uint64_t Enc = D->CompletedTop;
  uint64_t BotB = 0u;
  uint64_t BotSz = 0u;
  uint64_t B;
  uint64_t S;
  uint32_t N = 0u;

  (void)RkgPfsChunkSpan(D->CompletedBottom, &BotB, &BotSz);
  while (N < Max && RkgPfsChunkSpan(Enc, &B, &S) && !RkgPfsChunkListed(Base, N, B)) {
    uint64_t Hdr = 0u;

    Base[N] = B;
    Size[N] = S;
    N++;
    if (B == BotB || Read == 0 || Read(Arg, B, &Hdr, 1u) != 1u) {
      break;                                     // 走到 completed_bottom，或块头读不到
    }
    Enc = Hdr;                                   // next 为 0 时下一轮 RkgPfsChunkSpan 返回 0
  }
  if (N < Max && BotSz != 0u && !RkgPfsChunkListed(Base, N, BotB)) {
    Base[N] = BotB;                              // 链断在半路：completed_bottom 仍是本遍的块
    Size[N] = BotSz;
    N++;
  }
  if (N < Max && H != 0 && (H->Base & RKG_PFS_VA_MASK) != 0u && H->Size != 0u &&
      !RkgPfsChunkListed(Base, N, H->Base & RKG_PFS_VA_MASK)) {
    Base[N] = H->Base & RKG_PFS_VA_MASK;         // 堆描述符的当前块
    Size[N] = H->Size;
    N++;
  }
  return N;
}

// ---- 页错误状态字的解码（字段位置与表的出处见 pfscene.h） ----

void
RkgPfsFaultDecode (uint32_t Status, RKG_PFS_FAULT_SRC *Out)
{
  Out->Exception = Status & 0xFFu;
  Out->Access = (Status >> 8) & 3u;
  Out->Level = (Out->Exception >= 0xC0u && Out->Exception <= 0xC4u) ? Out->Exception - 0xC0u : RKG_PFS_NO_LEVEL;
  Out->SourceId = Status >> 16;
  Out->Core = (Out->SourceId >> 9) & 0x7Fu;
  Out->Utlb = (Out->SourceId >> 8) & 1u;
  Out->Requester = (Out->SourceId >> 4) & 0xFu;
}

const char *
RkgPfsAccessName (uint32_t Access)
{
  static const char *const Names[4] = { "ATOMIC", "EXECUTE", "READ", "WRITE" };

  return Names[Access & 3u];
}

const char *
RkgPfsCoreTypeName (uint32_t Core)
{
  if (Core <= 31u) {
    return "shader";
  }
  switch (Core) {
    case 33u: case 35u: case 37u: case 39u: case 41u: case 43u: case 45u: case 47u:
      return "l2c";
    case 48u:
      return "memsys";
    case 51u:
      return "tiler";
    case 55u:
      return "mmu";
    case 62u:
      return "csf";
    default:
      return "unknown";
  }
}

const char *
RkgPfsRequesterName (const RKG_PFS_FAULT_SRC *S)
{
  // 下标 = 内部请求者编号；空串 = 表里没有这一号
  static const char *const ShaderR[16] = { "ic0", "ic1", "adc", "", "scm", "vl", "plr", "fsdc",
                                           "lsc", "cse", "tb", "tmdi", "tmu0", "tmu1", "tma0", "tma1" };
  static const char *const ShaderW[16] = { "pcb", "", "", "", "", "", "", "", "lsc", "", "", "", "tb0", "tb1", "tb2", "tb3" };
  static const char *const TilerR[16] = { "pf", "pcache", "tcu", "idx", "", "", "", "", "", "", "", "", "", "", "", "" };
  static const char *const TilerW[16] = { "", "pcache_wb", "tcu_pcb", "", "", "", "", "", "", "", "", "", "", "", "", "" };
  const char *const       *Table;
  const char              *Name;

  if (S->Core <= 31u) {
    if (S->Utlb != 0u) {
      return "load-store-cache";
    }
    Table = (S->Access == 2u) ? ShaderR : ShaderW;
  } else if (S->Core == 51u) {
    if (S->Utlb != 0u) {
      return "polygon-list-writer";
    }
    Table = (S->Access == 2u) ? TilerR : TilerW;
  } else {
    return "-";
  }
  Name = Table[S->Requester & 0xFu];
  return (Name[0] != '\0') ? Name : "-";
}

// ---- 在进程映射里搜索等于出错地址的字 ----

int
RkgPfsScanMatch (uint64_t Word, uint64_t FaultVa)
{
  uint64_t Fa = FaultVa & RKG_PFS_VA_MASK;       // 两边都按低 48 位比（pfscene.h 的说明）
  uint64_t Wa = Word & RKG_PFS_VA_MASK;
  uint64_t Lo = (Fa >= RKG_PFS_SCAN_NEAR) ? Fa - RKG_PFS_SCAN_NEAR : 0u;
  uint64_t Hi = Fa + RKG_PFS_SCAN_NEAR;           // 右开；48 位的值加 0x80 不会越过 2^64

  if (Wa < RKG_PFS_MOV48_MIN || Wa < Lo) {
    return 0;
  }
  return (Wa < Hi) ? 1 : 0;
}

uint32_t
RkgPfsScanWords (const uint64_t *W, uint32_t N, uint64_t FaultVa, uint32_t *Idx, uint32_t Max)
{
  uint32_t Hits = 0u;
  uint32_t I;

  for (I = 0u; I < N; I++) {
    if (!RkgPfsScanMatch(W[I], FaultVa)) {
      continue;
    }
    if (Hits < Max) {
      Idx[Hits] = I;
    }
    Hits++;
  }
  return Hits;
}

// ---- 哨兵值 ----

uint64_t
RkgPfsHeapPoison (uint32_t ChunkSeq, uint32_t Off)
{
  return RKG_PFS_POISON_HEAP_BASE | ((uint64_t)(ChunkSeq & 0xFFFFu) << 24) | (uint64_t)(Off & 0xFFFFFFu);
}

void
RkgPfsHeapPoisonFill (volatile uint64_t *W, uint32_t Words, uint32_t ChunkSeq)
{
  uint32_t I;

  for (I = 0u; I < Words; I++) {
    W[I] = (I < RKG_PFS_HEAP_HDR_WORDS) ? 0u : RkgPfsHeapPoison(ChunkSeq, I * 8u);
  }
}

uint32_t
RkgPfsPoisonDecode (uint64_t V, uint32_t *Id, uint32_t *Off)
{
  uint64_t Tag = V >> RKG_PFS_POISON_TAG_SHIFT;

  *Id = 0u;
  *Off = 0u;
  if (Tag == (RKG_PFS_POISON_HEAP_BASE >> RKG_PFS_POISON_TAG_SHIFT)) {
    *Id = (uint32_t)((V >> 24) & 0xFFFFu);
    *Off = (uint32_t)(V & 0xFFFFFFu);
    return RKG_PFS_POISON_HEAP;
  }
  if (Tag == (RKG_PFS_POISON_POOL_BASE >> RKG_PFS_POISON_TAG_SHIFT)) {
    *Id = (uint32_t)((V >> 28) & 0xFFu);
    *Off = (uint32_t)(V & 0xFFFFFFFu);
    return RKG_PFS_POISON_POOL;
  }
  return RKG_PFS_POISON_NONE;
}

// ---- 增量渲染页错误的探针（规则见 pfscene.h） ----

uint32_t
RkgPfsSwitchOn (int Found, uint32_t Raw)
{
  return (Found != 0 && Raw != 0u) ? 1u : 0u;
}

uint32_t
RkgPfsCsRole (uint32_t Cs, uint32_t QueueCount, uint32_t PfHeapAll)
{
  if (PfHeapAll != 0u && QueueCount >= RKG_PFS_HWQ_QUEUES_MIN) {
    if (Cs == RKG_PFS_HWQ_CS_BASE + RKG_PFS_CS_VT) {
      return RKG_PFS_CS_VT;
    }
    if (Cs == RKG_PFS_HWQ_CS_BASE + RKG_PFS_CS_FRAG) {
      return RKG_PFS_CS_FRAG;
    }
    return RKG_PFS_ROLE_NONE;                        // 建组时的普通队列 CS 0/1/2 与计算硬件队列
  }
  return (RkgPfsTilerSrcReg(Cs) != 0u) ? Cs : RKG_PFS_ROLE_NONE;
}

void
RkgPfsPushAdd (RKG_PFS_PUSH_RING *R, const RKG_PFS_PUSH_REC *Rec)
{
  uint32_t At = R->Next % RKG_PFS_PUSH_LEN;

  R->Rec[At] = *Rec;
  R->Next = (At + 1u) % RKG_PFS_PUSH_LEN;
  if (R->Count < RKG_PFS_PUSH_LEN) {
    R->Count++;
  }
  R->Total++;
}

uint32_t
RkgPfsPushSnapshot (const RKG_PFS_PUSH_RING *R, RKG_PFS_PUSH_REC *Out, uint32_t Max)
{
  uint32_t Count = (R->Count < RKG_PFS_PUSH_LEN) ? R->Count : RKG_PFS_PUSH_LEN;
  uint32_t First = (Count < RKG_PFS_PUSH_LEN) ? 0u : R->Next % RKG_PFS_PUSH_LEN;   // 写满后最旧的是下一条要覆盖的
  uint32_t Skip = (Count > Max) ? Count - Max : 0u;                                // 放不下时留最新的 Max 条
  uint32_t N = 0u;
  uint32_t I;

  for (I = Skip; I < Count; I++) {
    Out[N++] = R->Rec[(First + I) % RKG_PFS_PUSH_LEN];
  }
  return N;
}

uint32_t
RkgPfsPreambleFlushBits (const uint64_t *Instrs, uint32_t N)
{
  uint32_t I;

  for (I = 0u; I < N; I++) {
    if ((uint32_t)(Instrs[I] >> 56) == RKG_PFS_FLUSH2_OP) {
      return (uint32_t)(Instrs[I] & 0xFFFu);
    }
  }
  return RKG_PFS_PREAMBLE_NONE;
}
