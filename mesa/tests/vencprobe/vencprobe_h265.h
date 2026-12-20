/*
 * gpu-win/mesa/tests/vencprobe/vencprobe_h265.h：编码探针的 HEVC 一组（-h265e）与 -dump 的 HEVC 段。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VENC
 *
 * 用途：-h265e 按 vencprobe_core.h 的 HEVC 段表（VpcH265SegmentPlan）编六段。每帧由库的 venc_h265_build
 * 出写表、经同一个编码节点提交、按这一帧的用户序号取结果环的一项、由库的 venc_h265_finish 判定；段末核
 * 整段码流的语法（VpcCheckH265Syntax）与 0x400C 换算的平均 QP（除数按编码尺寸里的 8×8 块数，
 * VpcH265Geometry）；图样 B 的段另判帧间预测（P 帧远小于 IDR）；隔一段别的编码再编一遍，两遍逐字节相同，
 * 不同时写出第一处不同的帧与字节偏移。4096×2304 一段另判 SPS 的 general_level_idc。没有编码节点时整
 * 组 SKIP 并写原因。-save 时每段写 .265、.yuv 与 .md5。-fill <字节> 时每段第一帧之前把重建帧、缩略帧与
 * 同位运动矢量缓冲填成这个字节（诊断硬件是否读到本序列没有写过的区域）。-dump 的 HEVC 段在 H.264 各段之后，
 * 按同一份固定假地址打印每帧的条目数、地址条目数、0x3B4 与 0x3B8；-regs 时另逐条打印每帧的写表。
 *
 * 约束：本文件是 vencprobe.c 的一部分（由它在 -dump 一节的 VphDumpPlaces 之后包含，那里已定义它用到的
 * 分配、提交、护栏、-save 与假地址），不单独编译。复用 vencprobe.c 里与格式无关的辅助函数：Vpk* 的适配
 * 器、设备、上下文、分配与提交（VpkUp、VpkBlockCreate、VpkStep、VpkEncResult、VpkDown），VphSubmit（交
 * 出 g_vphSp 的那一张写表），VphGuardsCheck（五块要写的分配），VpkGuardIntact，以及 Vpc* 的纯逻辑。它
 * 们的签名与行为不改，H.264 一支的循环因此保持原样：段循环、两遍比对、判定与 .md5 的记录在两种格式各
 * 有一份，代价是骨架重复。
 *
 * 与 H.264 一支的差别都来自库的接口：布局 VENC_H265_LAYOUT 多一份同位运动矢量缓冲 CmvSize（TMVP 关也
 * 照布局分配，库的每帧写表给 0x29C、0x2A0 两个地址，所以也核这两块的护栏页）；序列状态 VENC_H265_SEQ
 * 只有 POC、重建帧号与 HaveIdr（没有 frame_num 与 idr_pic_id）；IDR 帧由 venc_h265_build 把 VPS、SPS 与
 * PPS 写进码流缓冲开头，P 帧的码流里没有参数集。序列状态只看片头字段，与状态读数无关，-dump 因此可用
 * 假的读数推进它。
 *
 * 输出行见 docs/video/testing/vencprobe/reference.md 第 4、7 节；每项的含义见同目录的 testing.md。
 */

#ifndef VENCPROBE_H265_H
#define VENCPROBE_H265_H

#include "venc_h265.h"

/* 段表的帧类型、profile 与库的枚举同值：两边不一致时这里编不过。 */
_Static_assert (VPC_PLAN_IDR == VENC_H265_FRAME_IDR, "VPC_PLAN_IDR is VENC_H265_FRAME_IDR");
_Static_assert (VPC_PLAN_P == VENC_H265_FRAME_P, "VPC_PLAN_P is VENC_H265_FRAME_P");
_Static_assert (VPC_PLAN_I == VENC_H265_FRAME_I, "VPC_PLAN_I is VENC_H265_FRAME_I");
_Static_assert (VPC_H265_PROFILE_MAIN == VENC_H265_PROFILE_MAIN, "profile 1 on both sides");

/* HEVC 可写表的偏移数：库的入口通过时写表恰好这么多条（每个偏移一次），-dump 按它核条目数。 */
#define VPH265_WTAB_ENTRIES 1419u

/* 基础段两个语法寄存器（0x3B4、0x3B8）在 HEVC 下的取值，与尺寸、参数无关：-dump 每帧核这两个读数。 */
#define VPH265_REGS_SPS 0x001C0001u
#define VPH265_REGS_PPS 0x00222D40u

/* 4096×2304 按 Table A.8 与 A.9 是 level 6.0：general_level_idc 是级数乘 30，即 180。 */
#define VPH265_LEVEL_6_0_IDC 180u

/* 一段的八块缓冲与它们的大小。Src 是 NV12 输入（亮度在前、色度在行距 × 对齐高处），Stream 是码流缓冲，
   Recn 是两份重建帧，Thumb 是两份缩略帧，Cmv 是两份同位运动矢量缓冲。大小按这一段里最大的那一帧算。 */
typedef struct {
  VPK_BLOCK Src;
  VPK_BLOCK Stream;
  VPK_BLOCK Recn[2];
  VPK_BLOCK Thumb[2];
  VPK_BLOCK Cmv[2];
  uint64_t  SrcBytes;
  uint64_t  StreamBytes;
  uint64_t  RecnBytes;
  uint64_t  ThumbBytes;
  uint64_t  CmvBytes;
} VPH265_BLOCKS;

/* 一段的地址：-h265e 用分配映射到的 GPU 地址，-dump 用固定的假地址。StreamCap 是码流缓冲的容量。 */
typedef struct {
  uint64_t Src;
  uint8_t *SrcCpu;
  uint64_t Stream;
  uint8_t *StreamCpu;
  uint64_t Recn[2];
  uint64_t Thumb[2];
  uint64_t Cmv[2];
  uint32_t StreamCap;
} VPH265_PLACES;

/* 一段的库状态与这一段这一遍的码流。写表是 16 KB，放静态区不放栈上（与设备侧的状态同大小）。Run 只用到
   逐帧的字节数、平均 QP 与整段长度：-h265e 不解码，PSNR 与 MD5 由电脑上的 -verify 给出。 */
typedef struct {
  VENC_WTAB_PRIV Priv;
  VENC_H265_PS   Ps;
  VENC_H265_SEQ  Seq;
  VENC_H265_OUT  Out;
  VPH_RUN        Run;
  uint8_t       *Stream;
  size_t         StreamCap;
} VPH265_STATE;

static VPK_APP     g_vph265App;
static VPH265_STATE g_vph265State;
static uint8_t    *g_vph265Pass1[VPC_H265_SEG_MAX];   /* 第一遍每一段的整段码流，第二遍逐字节比 */
static size_t      g_vph265Pass1Bytes[VPC_H265_SEG_MAX];
static uint32_t    g_vph265Pass1Frames[VPC_H265_SEG_MAX][VPC_SEG_MAX_FRAMES];   /* 第一遍逐帧的字节数 */

/* -fill 不给时的取值：不填重建帧、缩略帧与同位运动矢量缓冲。 */
#define VPH265_FILL_NONE (-1)

/* 一段里每帧的布局。行距取宽按 16 向上对齐（库要求不小于宽、是 16 的倍数）。返回 1 = 每帧都算成。 */
static int
Vph265SegLayouts (const VPC_PLAN_SEGMENT *Seg, VENC_H265_LAYOUT *Layout, char *Why, size_t Cap)
{
  uint32_t I;

  for (I = 0u; I < Seg->FrameCount; I++) {
    VENC_H265_LAYOUT_ERROR Le;
    uint32_t               Stride = ((Seg->Frame[I].Width + 15u) & ~15u);

    if (venc_h265_layout (Seg->Frame[I].Width, Seg->Frame[I].Height, Seg->Profile, Stride, &Layout[I], &Le) !=
        VENC_H265_LAYOUT_OK) {
      snprintf (Why, Cap, "the library refused the layout of frame %u: %s = %u (%s)", I,
                (Le.Field != NULL) ? Le.Field : "?", Le.Value, venc_h265_layout_reason_name (Le.Code));
      return 0;
    }
  }
  return 1;
}

/* 这一段的八块缓冲各要多大：每帧布局的最大值。 */
static void
Vph265SegSizes (const VPC_PLAN_SEGMENT *Seg, const VENC_H265_LAYOUT *Layout, VPH265_BLOCKS *B)
{
  uint32_t I;

  B->SrcBytes    = 0u;
  B->StreamBytes = 0u;
  B->RecnBytes   = 0u;
  B->ThumbBytes  = 0u;
  B->CmvBytes    = 0u;
  for (I = 0u; I < Seg->FrameCount; I++) {
    if (Layout[I].InputSize > B->SrcBytes) {
      B->SrcBytes = Layout[I].InputSize;
    }
    if (Layout[I].StreamMin > B->StreamBytes) {
      B->StreamBytes = Layout[I].StreamMin;
    }
    if (Layout[I].RecnSize > B->RecnBytes) {
      B->RecnBytes = Layout[I].RecnSize;
    }
    if (Layout[I].ThumbSize > B->ThumbBytes) {
      B->ThumbBytes = Layout[I].ThumbSize;
    }
    if (Layout[I].CmvSize > B->CmvBytes) {
      B->CmvBytes = Layout[I].CmvSize;
    }
  }
}

/* 一段的八块分配：建分配、映射到 4 GiB 以下、驻留、0xE02 核第一页与护栏页。任何一块失败时返回 0（已经建
   好的由 Vph265BlocksDown 拆掉）。标签各差一，日志里据此分辨是哪一块。 */
static int
Vph265BlocksUp (VPK_APP *A, const VPC_PLAN_SEGMENT *Seg, VPH265_BLOCKS *B, char *Why, size_t Cap)
{
  UINT64 Min = (A->ResvSize != 0u) ? (A->ResvStart + A->ResvSize) : VPK_LOW_ADDRESS;
  char   What[96];
  UINT32 I;

  snprintf (What, sizeof (What), "%-14s source", Seg->Name);
  if (VpkBlockCreate (A, B->SrcBytes, Min, VPK_LABEL_BLOCK + 0u, &B->Src, What) == 0) {
    snprintf (Why, Cap, "%s: the %llu-byte NV12 input could not be mapped and made resident", Seg->Name,
              (unsigned long long)B->SrcBytes);
    return 0;
  }
  snprintf (What, sizeof (What), "%-14s stream", Seg->Name);
  if (VpkBlockCreate (A, B->StreamBytes, Min, VPK_LABEL_BLOCK + 1u, &B->Stream, What) == 0) {
    snprintf (Why, Cap, "%s: the %llu-byte stream buffer could not be mapped and made resident", Seg->Name,
              (unsigned long long)B->StreamBytes);
    return 0;
  }
  for (I = 0u; I < 2u; I++) {
    snprintf (What, sizeof (What), "%-14s recn %u", Seg->Name, I);
    if (VpkBlockCreate (A, B->RecnBytes, Min, VPK_LABEL_BLOCK + 2u + I, &B->Recn[I], What) == 0) {
      snprintf (Why, Cap, "%s: reconstructed frame %u (%llu bytes) could not be mapped and made resident",
                Seg->Name, I, (unsigned long long)B->RecnBytes);
      return 0;
    }
  }
  for (I = 0u; I < 2u; I++) {
    snprintf (What, sizeof (What), "%-14s thumb %u", Seg->Name, I);
    if (VpkBlockCreate (A, B->ThumbBytes, Min, VPK_LABEL_BLOCK + 4u + I, &B->Thumb[I], What) == 0) {
      snprintf (Why, Cap, "%s: thumbnail %u (%llu bytes) could not be mapped and made resident", Seg->Name, I,
                (unsigned long long)B->ThumbBytes);
      return 0;
    }
  }
  for (I = 0u; I < 2u; I++) {
    snprintf (What, sizeof (What), "%-14s cmv %u", Seg->Name, I);
    if (VpkBlockCreate (A, B->CmvBytes, Min, VPK_LABEL_BLOCK + 6u + I, &B->Cmv[I], What) == 0) {
      snprintf (Why, Cap, "%s: collocated motion vector buffer %u (%llu bytes) could not be mapped and made "
                "resident", Seg->Name, I, (unsigned long long)B->CmvBytes);
      return 0;
    }
  }
  return 1;
}

/* 拆掉这一段的八块分配（没有建过的按空处理）。 */
static void
Vph265BlocksDown (VPK_APP *A, VPH265_BLOCKS *B)
{
  UINT32 I;

  for (I = 0u; I < 2u; I++) {
    VpkBlockDestroy (A, &B->Cmv[I]);
    VpkBlockDestroy (A, &B->Thumb[I]);
    VpkBlockDestroy (A, &B->Recn[I]);
  }
  VpkBlockDestroy (A, &B->Stream);
  VpkBlockDestroy (A, &B->Src);
}

/* 一段的缓冲地址：分配建好之后取它们映射到的 GPU 地址与 CPU 映射。G 是交给 VphGuardsCheck 的五块（码流、
   两份重建帧、两份缩略帧），Cmv 的两块由 Vph265CmvGuards 另核。 */
static void
Vph265PlacesGpu (const VPH265_BLOCKS *B, VPH265_PLACES *P, VPH_PLACES *G)
{
  memset (P, 0, sizeof (*P));
  memset (G, 0, sizeof (*G));
  P->Src        = B->Src.Gpu;
  P->SrcCpu     = (uint8_t *)B->Src.Cpu;
  P->Stream     = B->Stream.Gpu;
  P->StreamCpu  = (uint8_t *)B->Stream.Cpu;
  P->StreamCap  = (uint32_t)B->Stream.Bytes;
  P->Recn[0]    = B->Recn[0].Gpu;
  P->Recn[1]    = B->Recn[1].Gpu;
  P->Thumb[0]   = B->Thumb[0].Gpu;
  P->Thumb[1]   = B->Thumb[1].Gpu;
  P->Cmv[0]     = B->Cmv[0].Gpu;
  P->Cmv[1]     = B->Cmv[1].Gpu;
  G->Stream     = B->Stream.Gpu;
  G->StreamCap  = (uint32_t)B->Stream.Bytes;
  G->Written[0] = &B->Stream;
  G->Written[1] = &B->Recn[0];
  G->Written[2] = &B->Recn[1];
  G->Written[3] = &B->Thumb[0];
  G->Written[4] = &B->Thumb[1];
}

/* 两份同位运动矢量缓冲的护栏页：TMVP 关时硬件仍照 0x29C、0x2A0 给的两个地址写，写越界同样要查得出。
   返回 1 = 两块都没有变；否则 Why 写块名、地址与第一个变了的字节。 */
static int
Vph265CmvGuards (const VPH265_BLOCKS *B, const char *Name, char *Why, size_t Cap)
{
  uint32_t I;

  for (I = 0u; I < 2u; I++) {
    const VPK_BLOCK *Blk = &B->Cmv[I];
    size_t           Off = 0u;

    if (VpkGuardIntact (Blk, &Off) == 0) {
      snprintf (Why, Cap, "%s: the guard page of the cmv %u block (va 0x%llX + %llu) changed at byte %llu to 0x%02X "
                "(filled with 0x%02X): the job wrote past the end of the %llu-byte allocation", Name, I,
                (unsigned long long)Blk->Gpu, (unsigned long long)Blk->GuardOffset, (unsigned long long)Off,
                (unsigned)((const uint8_t *)Blk->Cpu)[(size_t)Blk->GuardOffset + Off], (unsigned)VPK_GUARD_BYTE,
                (unsigned long long)Blk->Bytes);
      return 0;
    }
  }
  return 1;
}

/*
 * -fill：把这一段的两份重建帧、两份缩略帧与两份同位运动矢量缓冲的数据区全部填成 Fill（护栏页不动）。在一段的
 * 第一帧之前调用，两遍都填。硬件只读本序列写过的区域时，填什么值码流都相同；两次运行分别填 00 与 ff 得到不同的
 * 码流，说明硬件读到了本序列没有写过的缓冲区域。分配都有 CPU 映射（VpkBlockCreate 建分配时锁定得到）。
 */
static void
Vph265FillRefs (const VPH265_BLOCKS *B, uint8_t Fill)
{
  const VPK_BLOCK *List[6];
  uint32_t         I;

  List[0] = &B->Recn[0];
  List[1] = &B->Recn[1];
  List[2] = &B->Thumb[0];
  List[3] = &B->Thumb[1];
  List[4] = &B->Cmv[0];
  List[5] = &B->Cmv[1];
  for (I = 0u; I < 6u; I++) {
    if (List[I]->Cpu != NULL) {
      memset (List[I]->Cpu, Fill, (size_t)List[I]->Bytes);
    }
  }
}

/* 段尾追加一段码流；容量不够时按倍增重开。返回 1 = 写进去了。与 H.264 一支的 VphStreamAppend 同一做法：
   那个函数的入参是 VPH_STATE，两种格式的状态结构不同，这里另写一份而不改它的签名。 */
static int
Vph265StreamAppend (VPH265_STATE *S, const uint8_t *Data, size_t Bytes)
{
  size_t   Need = S->Run.StreamBytes + Bytes;
  size_t   Cap;
  uint8_t *P;

  if (Need > S->StreamCap) {
    Cap = (S->StreamCap != 0u) ? S->StreamCap : (size_t)0x10000u;
    while (Cap < Need) {
      Cap *= 2u;
    }
    P = (uint8_t *)realloc (S->Stream, Cap);
    if (P == NULL) {
      return 0;
    }
    S->Stream    = P;
    S->StreamCap = Cap;
  }
  memcpy (S->Stream + S->Run.StreamBytes, Data, Bytes);
  S->Run.StreamBytes = Need;
  return 1;
}

/*
 * 段表第 I 帧的库输入：配置取段表（profile 1、level 下限 0 = 只按尺寸取），八块地址取 P，序列状态取 S->Seq，
 * 预留区按调用方给的（设备上是本进程的，-dump 是固定的假值）。码率出参 Rc 由调用方给：-h265e 与 -dump 给
 * NULL（固定 QP，写表与不开码率控制时逐字节相同），-rc 给这一帧的码率决定。三处交给库的输入因此相同。
 */
static void
Vph265EncFill (const VPC_PLAN_SEGMENT *Seg, const VPC_PLAN_FRAME *F, const VPH265_PLACES *P, VENC_H265_LAYOUT *Layout,
               VPH265_STATE *S, uint64_t ResvStart, uint64_t ResvSize, const VENC_RC_FRAME *Rc, VENC_H265_ENCODE *Enc)
{
  memset (Enc, 0, sizeof (*Enc));
  Enc->Width     = F->Width;
  Enc->Height    = F->Height;
  Enc->Profile   = Seg->Profile;
  Enc->LevelMin  = VENC_H265_LEVEL_NONE;
  Enc->FrameType = F->FrameType;
  Enc->Qp        = F->Qp;
  Enc->Seq       = S->Seq;
  Enc->SrcLuma   = (uint32_t)P->Src;
  Enc->SrcChroma = (uint32_t)(P->Src + Layout->ChromaStart);
  Enc->SrcStride = Layout->StrideY;
  Enc->Recn[0]   = (uint32_t)P->Recn[0];
  Enc->Recn[1]   = (uint32_t)P->Recn[1];
  Enc->Thumb[0]  = (uint32_t)P->Thumb[0];
  Enc->Thumb[1]  = (uint32_t)P->Thumb[1];
  Enc->Cmv[0]    = (uint32_t)P->Cmv[0];
  Enc->Cmv[1]    = (uint32_t)P->Cmv[1];
  Enc->Stream    = (uint32_t)P->Stream;
  Enc->StreamCpu = P->StreamCpu;
  Enc->StreamCap = P->StreamCap;
  Enc->Rc        = Rc;
  Enc->ResvStart = ResvStart;
  Enc->ResvSize  = ResvSize;
  Enc->Layout    = Layout;
  Enc->Ps        = &S->Ps;
  Enc->Priv      = &S->Priv;
}

/* 一帧的写表：填源图样 → 填库的输入 → 库出写表（IDR 帧另把 VPS、SPS 与 PPS 写进码流开头）→ 拷进 g_vphSp。
   返回 1 = 写表建成；失败时 Why 写库拒绝的字段。 */
static int
Vph265Build (VPK_APP *A, const VPC_PLAN_SEGMENT *Seg, uint32_t Index, const VPH265_PLACES *P,
             VENC_H265_LAYOUT *Layout, VPH265_STATE *S, char *Why, size_t Cap)
{
  const VPC_PLAN_FRAME  *F = &Seg->Frame[Index];
  VENC_H265_ENCODE       Enc;
  VENC_H265_BUILD_ERROR  BErr;

  if (P->SrcCpu != NULL) {
    VpcFillFrame (Seg->Pattern, F->Width, F->Height, Index, P->SrcCpu, Layout->StrideY,
                  P->SrcCpu + (size_t)Layout->ChromaStart, Layout->StrideY);
  }
  Vph265EncFill (Seg, F, P, Layout, S, A->ResvStart, A->ResvSize, NULL, &Enc);
  if (venc_h265_build (&Enc, &S->Out, &BErr) != VENC_H265_BUILD_OK) {
    snprintf (Why, Cap, "the library refused the write table of frame %u: %s = %u (%s, inner %u, register 0x%X)",
              Index, (BErr.Field != NULL) ? BErr.Field : "?", BErr.Value, venc_h265_build_reason_name (BErr.Code),
              BErr.Inner, BErr.Detail);
    return 0;
  }
  memcpy (&g_vphSp, &S->Priv, sizeof (g_vphSp));
  return 1;
}

/*
 * 编一帧：建写表（Vph265Build）→ 提交并取结果（VphSubmit，与 H.264 一支同一份 g_vphSp 与同一个结果环）→
 * 核八块分配的护栏页 → 库按状态段的读数判定（venc_h265_finish）→ 把这一帧的码流接在段尾 → 记下平均
 * QP。返回 1 = 通过；失败时 Why 写第一处不符。
 */
static int
Vph265Frame (VPK_APP *A, const VPC_PLAN_SEGMENT *Seg, uint32_t Index, const VPH265_BLOCKS *B, const VPH265_PLACES *P,
             const VPH_PLACES *G, VENC_H265_LAYOUT *Layout, VPH265_STATE *S, char *Why, size_t Cap)
{
  const VPC_PLAN_FRAME    *F = &Seg->Frame[Index];
  VENC_H265_FINISH_ERROR   FErr;
  VENC_H265_STATUS         St;
  VPC_H265_GEOMETRY        Geo;
  rkgpu_video_enc_result   Res;
  uint32_t                 Fence = 0u;
  uint32_t                 Total;
  char                     Name[96];

  if (Vph265Build (A, Seg, Index, P, Layout, S, Why, Cap) == 0) {
    return 0;
  }
  snprintf (Name, sizeof (Name), "%s-%u", Seg->Name, Index);
  if (VphSubmit (A, Name, NULL, &Res, &Fence, Why, Cap) == 0) {
    return 0;
  }
  if (VphGuardsCheck (G, Name, Why, Cap) == 0) {
    return 0;
  }
  if (Vph265CmvGuards (B, Name, Why, Cap) == 0) {
    return 0;
  }
  if (Res.ReadOk == 0u) {
    snprintf (Why, Cap, "frame %u (fence %u): the result says ReadOk 0, so the driver read no state register; the "
              "verdict %u with 0x02C = 0x%08X and 0x4000 = %u cannot be judged", Index, Fence, Res.Verdict, Res.Status,
              Res.BsBytes);
    return 0;
  }

  St.Status      = Res.Status;
  St.StreamBytes = Res.BsBytes;
  St.WritePtr    = Res.BsPtr;
  St.StreamCap   = P->StreamCap;
  if (venc_h265_finish (&St, &S->Out, &S->Seq, &FErr) != VENC_H265_FINISH_OK) {
    snprintf (Why, Cap, "frame %u (fence %u): the library rejected the job: %s = 0x%X (%s, error bits 0x%X, limit %u; "
              "0x02C = 0x%08X, 0x4000 = %u, 0x402C = 0x%08X)", Index, Fence, (FErr.Field != NULL) ? FErr.Field : "?",
              FErr.Value, venc_h265_finish_reason_name (FErr.Code), FErr.Bits, FErr.Limit, Res.Status, Res.BsBytes,
              Res.BsPtr);
    return 0;
  }

  Total = S->Out.FrameBytes;
  if ((Total == 0u) || (Total > P->StreamCap) || (P->StreamCpu == NULL)) {
    snprintf (Why, Cap, "frame %u: the judged length %u byte(s) does not fit the %u-byte stream buffer", Index, Total,
              P->StreamCap);
    return 0;
  }
  S->Run.FrameStart[Index] = (uint32_t)S->Run.StreamBytes;
  if (Vph265StreamAppend (S, P->StreamCpu, Total) == 0) {
    snprintf (Why, Cap, "frame %u: out of memory for the segment stream (%llu byte(s) so far)", Index,
              (unsigned long long)S->Run.StreamBytes);
    return 0;
  }
  S->Run.FrameStart[Index + 1u] = (uint32_t)S->Run.StreamBytes;
  S->Run.FrameBytes[Index]      = Total;
  VpcH265Geometry (F->Width, F->Height, &Geo);
  S->Run.AvgQp[Index] = VpcAverageQp (Res.QpSum, Geo.Blocks);

  Info ("h265e %s frame %u: %ux%u %s qp %u, %u byte(s) (%u entry(ies), %u address(es)); fence %u, avg qp %.2f, "
        "0x02C 0x%08X", Seg->Name, Index, F->Width, F->Height, VpcPlanTypeName (F->FrameType), F->Qp,
        Total, S->Out.EntryCount, S->Out.AddressCount, Fence, S->Run.AvgQp[Index], Res.Status);
  return 1;
}

/* 一段编一遍：序列状态从头开始，逐帧调 Vph265Frame。返回 1 = 每帧都通过。 */
static int
Vph265SegmentRun (VPK_APP *A, const VPC_PLAN_SEGMENT *Seg, const VPH265_BLOCKS *B, const VPH265_PLACES *P,
                  const VPH_PLACES *G, VENC_H265_LAYOUT *Layout, VPH265_STATE *S, char *Why, size_t Cap)
{
  uint32_t I;

  memset (&S->Seq, 0, sizeof (S->Seq));
  memset (&S->Run, 0, sizeof (S->Run));
  for (I = 0u; I < Seg->FrameCount; I++) {
    if (Vph265Frame (A, Seg, I, B, P, G, &Layout[I], S, Why, Cap) == 0) {
      return 0;
    }
  }
  return 1;
}

/*
 * 一段编一遍并交出整段码流：建这一段的八块缓冲 →（Fill 不是 VPH265_FILL_NONE 时按 -fill 填参考类缓冲）→
 * 编 → 拆缓冲。*Stream 由调用方 free。返回 1 = 通过（提交、栅栏、结果、八块的护栏页、库的判定）。
 */
static int
Vph265EncodeOnce (VPK_APP *A, const VPC_PLAN_SEGMENT *Seg, VENC_H265_LAYOUT *Layout, int Fill, VPH265_STATE *S,
                  uint8_t **Stream, size_t *Bytes, char *Why, size_t Cap)
{
  VPH265_BLOCKS Blk;
  VPH265_PLACES P;
  VPH_PLACES    G;
  int           Ok;

  *Stream = NULL;
  *Bytes  = 0u;
  if (Vph265SegLayouts (Seg, Layout, Why, Cap) == 0) {
    return 0;
  }
  memset (&Blk, 0, sizeof (Blk));
  Vph265SegSizes (Seg, Layout, &Blk);
  if (Vph265BlocksUp (A, Seg, &Blk, Why, Cap) == 0) {
    Vph265BlocksDown (A, &Blk);
    return 0;
  }
  Vph265PlacesGpu (&Blk, &P, &G);
  if (Fill != VPH265_FILL_NONE) {
    Vph265FillRefs (&Blk, (uint8_t)Fill);
  }
  Ok = Vph265SegmentRun (A, Seg, &Blk, &P, &G, Layout, S, Why, Cap);
  Vph265BlocksDown (A, &Blk);
  if (Ok == 0) {
    return 0;
  }
  *Stream = S->Stream;
  *Bytes  = S->Run.StreamBytes;
  S->Stream    = NULL;
  S->StreamCap = 0u;
  return 1;
}

/*
 * 语法核对的期望：几何六项按段表（VpcH265ExpectGeometry），其余从库的参数集输出填（profile、level、色度格式、
 * POC 位数与三件编码器约定）。位深两项写 0：库只写 8 位，参数集结构里没有位深字段。
 *
 * 逐帧的期望按段表填：帧内帧（IDR 与非 IDR 的 I）是 I 片，其余是 P 片；POC 等于帧号（每段只有第 0 帧是 IDR，
 * 库的结果判定每通过一帧加一，按 65536 回绕，本段最多 10 帧不会碰上回绕）；片 QP 是段表的 QP；NAL 类型 IDR 取
 * IDR_W_RADL、I 取 CRA_NUT、P 取 TRAIL_R；短期参考集帧内帧 0 项、P 帧 1 项（只参考上一帧）。
 */
static void
Vph265Expect (const VPC_PLAN_SEGMENT *Seg, const VENC_H265_PS *Ps, VPC_H265_EXPECT *Want,
              VPC_H265_FRAME_WANT *Frames)
{
  uint32_t I;

  memset (Want, 0, sizeof (*Want));
  memset (Frames, 0, sizeof (VPC_H265_FRAME_WANT) * Seg->FrameCount);
  VpcH265ExpectGeometry (&Seg->Frame[0], Want);
  Want->ProfileIdc           = Ps->Profile;
  Want->LevelIdc             = Ps->LevelIdc;
  Want->ChromaFormatIdc      = Ps->ChromaFormatIdc;
  Want->BitDepthLumaMinus8   = 0u;
  Want->BitDepthChromaMinus8 = 0u;
  Want->Log2MaxPocLsbMinus4  = Ps->Log2MaxPocLsbMinus4;
  Want->NumShortTermRps      = Ps->NumShortTermRefPicSets;
  Want->TemporalMvp          = Ps->TemporalMvpEnabled;
  Want->DeblockingOverride   = Ps->DeblockingOverrideEnabled;
  for (I = 0u; I < Seg->FrameCount; I++) {
    Frames[I].SliceType = (VpcPlanIntra (Seg->Frame[I].FrameType) != 0) ? HPHE_SLICE_I : HPHE_SLICE_P;
    Frames[I].PocLsb    = I;
    Frames[I].Qp        = Seg->Frame[I].Qp;
    Frames[I].NalType   = (Seg->Frame[I].FrameType == VPC_PLAN_IDR) ? VENC_H265_NAL_IDR_W_RADL
                          : ((Seg->Frame[I].FrameType == VPC_PLAN_I) ? VENC_H265_NAL_CRA_NUT : VENC_H265_NAL_TRAIL_R);
    Frames[I].RpsCount  = (VpcPlanIntra (Seg->Frame[I].FrameType) != 0) ? 0u : 1u;
  }
}

/*
 * 一段的判据，两项（图样 B 的段另加一项，4096×2304 另加一项）：
 *
 *   h265e_<段名>-syntax       整段码流按 H.265 7.4 的次序解析：VPS、SPS、PPS 三项在 IDR 访问单元的开头
 *                             （7.4.2.4.4），SPS 与 PPS 的字段、逐帧的片类型、POC 低位、片 QP、NAL 类型与短期
 *                             参考集的项数与期望相同，片头末尾的 byte_alignment() 成立，帧数相等。
 *   h265e_<段名>-qp           0x400C 的 QP 和除以编码尺寸里的 8×8 块数应当等于设定的 QP；容差只吸收这份换算的
 *                             取整（VPC_AVG_QP_TOL）。
 *   h265e_<段名>-inter        图样 B 的段：每个 P 帧的字节数 × 10 不超过 IDR（VpcInterOk）。
 *   h265e_level6              4096×2304 一段的 SPS 报 general_level_idc 180（level 6.0，Table A.8）：这一项不取
 *                             库的输出，按尺寸自己判。
 *
 * 作业与库的判定（每帧）与两遍比对由调用方判，见 VpRunH265e。
 */
static void
Vph265JudgeSegment (const VPC_PLAN_SEGMENT *Seg, const VPH265_STATE *S, const uint8_t *Stream, size_t Bytes)
{
  VPC_H265_EXPECT      Want;
  VPC_H265_FRAME_WANT  Frames[VPC_SEG_MAX_FRAMES];
  VPC_H265_SYNTAX      Syn;
  char                 Name[96];
  char                 Why[640];
  uint32_t             I;
  int                  SpsValid = 1;
  int                  Rc;

  Vph265Expect (Seg, &S->Ps, &Want, Frames);
  Rc = VpcCheckH265Syntax (Stream, Bytes, &Want, Frames, Seg->FrameCount, &Syn);
  if ((Rc == VPC_SYNTAX_BAD_STREAM) && (Syn.ErrPlace != NULL) &&
      ((strcmp (Syn.ErrPlace, "nal") == 0) || (strcmp (Syn.ErrPlace, "sps") == 0))) {
    SpsValid = 0;
  }
  /* 段里有非 IDR 的帧内帧时逐帧写出片头的读数：核硬件为 CRA 写的片头（判定仍是下面的 -syntax 一项）。 */
  if (VpcPlanHasI (Seg->Frame, Seg->FrameCount) != 0) {
    for (I = 0u; I < Syn.HdrCount; I++) {
      const VPC_H265_HDR *H = &Syn.Hdr[I];
      char                NoOut[16];
      char                Align[16];

      if (H->NoOutputOfPriorPics == VPC_H265_NOCARE) {
        snprintf (NoOut, sizeof (NoOut), "absent");
      } else {
        snprintf (NoOut, sizeof (NoOut), "%u", H->NoOutputOfPriorPics);
      }
      snprintf (Align, sizeof (Align), "%s",
                (H->AlignOk == VPC_H265_NOCARE) ? "unread" : ((H->AlignOk != 0u) ? "ok" : "bad"));
      Info ("h265e %s frame %u (%s): nal_unit_type %u, no_output_of_prior_pics_flag %s, slice_type %u, "
            "slice_pic_order_cnt_lsb %u, short-term rps pictures %u, byte_alignment %s", Seg->Name, I,
            VpcPlanTypeName (Seg->Frame[I].FrameType), H->NalType, NoOut, H->SliceType, H->PocLsb, H->RpsCount,
            Align);
    }
  }
  snprintf (Name, sizeof (Name), "h265e_%s-syntax", Seg->Name);
  Why[0] = '\0';
  if (Rc == VPC_SYNTAX_OK) {
    Info ("h265e %s: the stream parses: %u NAL(s), %u slice(s), %u picture(s), level %u, coded %ux%u, conf win "
          "right %u bottom %u", Seg->Name, Syn.NalCount, Syn.SliceCount, Syn.PictureCount, Syn.Sps.LevelIdc,
          Syn.Sps.Width, Syn.Sps.Height, Syn.Sps.ConfWinRightOffset, Syn.Sps.ConfWinBottomOffset);
    Test (Name, 1, "");
  } else if (Rc == VPC_SYNTAX_MISMATCH) {
    if (Syn.Frame == VPC_H265_FRAME_NONE) {
      snprintf (Why, sizeof (Why), "%s: a field of the stream differs from the configuration: %s want %lld got %lld",
                Seg->Name, (Syn.Field != NULL) ? Syn.Field : "?", (long long)Syn.Want, (long long)Syn.Got);
    } else {
      snprintf (Why, sizeof (Why), "%s frame %u: %s want %lld got %lld", Seg->Name, Syn.Frame,
                (Syn.Field != NULL) ? Syn.Field : "?", (long long)Syn.Want, (long long)Syn.Got);
    }
    Test (Name, 0, Why);
  } else {
    snprintf (Why, sizeof (Why), "%s: the stream does not parse at %s (parser code %d, field %s = %u, %u NAL(s))",
              Seg->Name, (Syn.ErrPlace != NULL) ? Syn.ErrPlace : "?", Syn.Err,
              (Syn.ErrField != NULL) ? Syn.ErrField : "-", Syn.ErrValue, Syn.NalCount);
    Test (Name, 0, Why);
  }

  /* 平均 QP：固定 QP、不开 AQ 时编码尺寸里每个 8×8 块的 QP 都是设定值，QP 和除以块数应当等于它。 */
  snprintf (Name, sizeof (Name), "h265e_%s-qp", Seg->Name);
  Why[0] = '\0';
  for (I = 0u; I < Seg->FrameCount; I++) {
    if (VpcAvgQpOk (S->Run.AvgQp[I], Seg->Frame[I].Qp) == 0) {
      VPC_H265_GEOMETRY Geo;

      VpcH265Geometry (Seg->Frame[I].Width, Seg->Frame[I].Height, &Geo);
      snprintf (Why, sizeof (Why), "frame %u: 0x400C gives an average qp of %.2f over %u 8x8 block(s), want %u", I,
                S->Run.AvgQp[I], Geo.Blocks, Seg->Frame[I].Qp);
      Test (Name, 0, Why);
      break;
    }
  }
  if (I >= Seg->FrameCount) {
    Test (Name, 1, "");
  }

  /* 帧间预测：图样 B 的段每个 P 帧都要远小于 IDR（VpcInterOk） */
  if (Seg->Pattern == VPC_PATTERN_B) {
    VphInterJudge ("h265e_", Seg, S->Run.FrameBytes);
  }

  /* 4096×2304 的 level：按 Table A.8 与 A.9 是 6.0，SPS 的 general_level_idc 应当是 180。 */
  if (strcmp (Seg->Name, "hevc_4096x2304") == 0) {
    Why[0] = '\0';
    if (SpsValid == 0) {
      snprintf (Why, sizeof (Why), "%s: the SPS did not parse, so general_level_idc cannot be read (see the syntax item)",
                Seg->Name);
      Test ("h265e_level6", 0, Why);
    } else if (Syn.Sps.LevelIdc != VPH265_LEVEL_6_0_IDC) {
      snprintf (Why, sizeof (Why), "%s: general_level_idc is %u, want %u (level 6.0 for 4096x2304 at 30 frames per "
                "second)", Seg->Name, Syn.Sps.LevelIdc, VPH265_LEVEL_6_0_IDC);
      Test ("h265e_level6", 0, Why);
    } else {
      Test ("h265e_level6", 1, "");
    }
  }
}

/* -save：写一段的 .265、源图样的 .yuv（NV12、紧凑行距）与逐帧的 .md5 文本。返回 1 = 三份都写成功。
   .md5 的格式与 H.264 一支相同；-h265e 不解码，psnr 三项写 0.00、md5 写 32 个 0（电脑上的 -verify 记下自己
   的解码结果），bytes 与 avg_qp 有实际读数。 */
static int
Vph265SaveSegment (const VPC_PLAN_SEGMENT *Seg, const VPH_RUN *Run, const uint8_t *Stream, size_t Bytes,
                   const char *Dir, char *Why, size_t Cap)
{
  char     Path[512];
  FILE    *F;
  uint32_t I;
  int      Ok = 1;

  snprintf (Path, sizeof (Path), "%s\\%s.265", Dir, Seg->Name);
  F = fopen (Path, "wb");
  if (F == NULL) {
    snprintf (Why, Cap, "cannot open %s for writing", Path);
    return 0;
  }
  Ok = (fwrite (Stream, 1u, Bytes, F) == Bytes) ? 1 : 0;
  fclose (F);
  if (Ok == 0) {
    snprintf (Why, Cap, "cannot write the %llu-byte stream to %s", (unsigned long long)Bytes, Path);
    return 0;
  }

  snprintf (Path, sizeof (Path), "%s\\%s.yuv", Dir, Seg->Name);
  F = fopen (Path, "wb");
  if (F == NULL) {
    snprintf (Why, Cap, "cannot open %s for writing", Path);
    return 0;
  }
  for (I = 0u; (I < Seg->FrameCount) && (Ok != 0); I++) {
    uint32_t W = Seg->Frame[I].Width;
    uint32_t H = Seg->Frame[I].Height;
    uint8_t *Y = (uint8_t *)malloc ((size_t)W * (size_t)H);
    uint8_t *C = (uint8_t *)malloc ((size_t)W * (size_t)(H / 2u));

    if ((Y == NULL) || (C == NULL)) {
      snprintf (Why, Cap, "frame %u: out of memory for the source frame", I);
      Ok = 0;
    } else {
      VpcFillFrame (Seg->Pattern, W, H, I, Y, W, C, W);
      if ((fwrite (Y, 1u, (size_t)W * (size_t)H, F) != (size_t)W * (size_t)H) ||
          (fwrite (C, 1u, (size_t)W * (size_t)(H / 2u), F) != (size_t)W * (size_t)(H / 2u))) {
        snprintf (Why, Cap, "frame %u: cannot write the source frame to %s", I, Path);
        Ok = 0;
      }
    }
    free (Y);
    free (C);
  }
  fclose (F);
  if (Ok == 0) {
    return 0;
  }

  snprintf (Path, sizeof (Path), "%s\\%s.md5", Dir, Seg->Name);
  F = fopen (Path, "wb");
  if (F == NULL) {
    snprintf (Why, Cap, "cannot open %s for writing", Path);
    return 0;
  }
  for (I = 0u; (I < Seg->FrameCount) && (Ok != 0); I++) {
    VPC_READING R;
    char        Line[256];
    size_t      Len;

    memset (&R, 0, sizeof (R));
    R.Bytes = Run->FrameBytes[I];
    R.AvgQp = Run->AvgQp[I];
    VpcRecordNoDecode (&R);
    Len = VpcRecordFormat (Line, sizeof (Line), I, &Seg->Frame[I], &R);
    if ((Len == 0u) || (fwrite (Line, 1u, Len, F) != Len)) {
      snprintf (Why, Cap, "frame %u: cannot write the record to %s", I, Path);
      Ok = 0;
    }
  }
  fclose (F);
  if (Ok == 0) {
    return 0;
  }
  Info ("save: %s\\%s.265, %s\\%s.yuv, %s\\%s.md5 (%llu byte(s) of stream, %u frame(s))", Dir, Seg->Name, Dir,
        Seg->Name, Dir, Seg->Name, (unsigned long long)Bytes, Seg->FrameCount);
  return 1;
}

/* 一段编不成或整组没有设备时，这一段其余各项的 SKIP（原因相同）。 */
static void
Vph265SkipRest (const VPC_PLAN_SEGMENT *Seg, const char *Why)
{
  char Name[96];

  snprintf (Name, sizeof (Name), "h265e_%s-syntax", Seg->Name);
  Skip (Name, Why);
  snprintf (Name, sizeof (Name), "h265e_%s-qp", Seg->Name);
  Skip (Name, Why);
  if (Seg->Pattern == VPC_PATTERN_B) {
    snprintf (Name, sizeof (Name), "h265e_%s-inter", Seg->Name);
    Skip (Name, Why);
  }
  snprintf (Name, sizeof (Name), "h265e_%s-determinism", Seg->Name);
  Skip (Name, Why);
}

/* 一整组 -h265e：适配器 → 编码节点 → 设备与上下文 → 五段各编一遍（作业与库的判定、语法、平均 QP、帧间预测、
   -save）→ 按左旋一段的次序再编一遍，与第一遍逐字节比（确定性，不同时写出第一处不同）。没有编码节点时整组
   SKIP 并写原因。Fill 是 -fill 的字节（VPH265_FILL_NONE = 不填），两遍的每一段都在第一帧之前填。 */
static void
VpRunH265e (const char *LuidArg, DWORD TimeoutMs, const char *SaveDir, int Fill)
{
  VPK_APP           *A = &g_vph265App;
  VPC_PLAN_SEGMENT   Segs[VPC_H265_SEG_MAX];
  VENC_H265_LAYOUT   Layout[VPC_SEG_MAX_FRAMES];
  char               Why[640];
  uint32_t           Count;
  uint32_t           S;
  uint32_t           K;

  memset (A, 0, sizeof (*A));
  memset (g_vph265Pass1, 0, sizeof (g_vph265Pass1));
  memset (g_vph265Pass1Bytes, 0, sizeof (g_vph265Pass1Bytes));
  memset (g_vph265Pass1Frames, 0, sizeof (g_vph265Pass1Frames));
  free (g_vph265State.Stream);
  memset (&g_vph265State, 0, sizeof (g_vph265State));
  A->TimeoutMs = TimeoutMs;
  snprintf (A->PidTag, sizeof (A->PidTag), "pid %016llX", (unsigned long long)(ULONG_PTR)GetCurrentProcessId ());

  Count = VpcH265SegmentPlan (Segs, VPC_H265_SEG_MAX);
  if (Count == 0u) {
    Test ("h265e", 0, "the segment plan could not be built");
    return;
  }
  if (VpkUp (A, LuidArg, Why, sizeof (Why)) == 0) {
    Info ("h265e: the device side is not available: %s", Why);
    for (S = 0u; S < Count; S++) {
      char Name[96];

      snprintf (Name, sizeof (Name), "h265e_%s", Segs[S].Name);
      Skip (Name, Why);
      Vph265SkipRest (&Segs[S], Why);
    }
    Skip ("h265e_level6", Why);
    VpkAdapterClose (A);
    return;
  }

  /* 第一遍：按段次序编，判据与 -save 都在这一遍 */
  for (S = 0u; S < Count; S++) {
    const VPC_PLAN_SEGMENT *Seg = &Segs[S];
    uint8_t                *Stream = NULL;
    size_t                  Bytes = 0u;
    char                    Name[96];

    snprintf (Name, sizeof (Name), "h265e_%s", Seg->Name);
    if (Vph265EncodeOnce (A, Seg, Layout, Fill, &g_vph265State, &Stream, &Bytes, Why, sizeof (Why)) == 0) {
      Test (Name, 0, Why);
      Vph265SkipRest (Seg, Why);
      if (strcmp (Seg->Name, "hevc_4096x2304") == 0) {
        Skip ("h265e_level6", Why);
      }
      g_vph265Pass1Bytes[S] = 0u;
      continue;
    }
    Test (Name, 1, "");
    Vph265JudgeSegment (Seg, &g_vph265State, Stream, Bytes);
    if (SaveDir != NULL) {
      if (Vph265SaveSegment (Seg, &g_vph265State.Run, Stream, Bytes, SaveDir, Why, sizeof (Why)) == 0) {
        snprintf (Name, sizeof (Name), "h265e_%s-save", Seg->Name);
        Test (Name, 0, Why);
      }
    }
    g_vph265State.Stream    = NULL;
    g_vph265State.StreamCap = 0u;
    g_vph265Pass1[S]      = Stream;
    g_vph265Pass1Bytes[S] = Bytes;
    memcpy (g_vph265Pass1Frames[S], g_vph265State.Run.FrameBytes, sizeof (g_vph265Pass1Frames[S]));
  }

  /* 第二遍：左旋一段的次序再编一遍，使每一段的两次编码之间都隔着别的段（不残留上一个作业的寄存器）。 */
  for (K = 1u; K <= Count; K++) {
    const VPC_PLAN_SEGMENT *Seg = &Segs[K % Count];
    uint8_t                *Stream = NULL;
    size_t                  Bytes = 0u;
    char                    Name[96];
    uint32_t                Index = K % Count;

    snprintf (Name, sizeof (Name), "h265e_%s-determinism", Seg->Name);
    if (g_vph265Pass1[Index] == NULL) {
      Skip (Name, "the first pass of this segment did not produce a stream");
      continue;
    }
    if (Vph265EncodeOnce (A, Seg, Layout, Fill, &g_vph265State, &Stream, &Bytes, Why, sizeof (Why)) == 0) {
      Test (Name, 0, Why);
      continue;
    }
    if ((Bytes != g_vph265Pass1Bytes[Index]) || (memcmp (Stream, g_vph265Pass1[Index], Bytes) != 0)) {
      VphPassDiffWhy (g_vph265Pass1[Index], g_vph265Pass1Bytes[Index], g_vph265Pass1Frames[Index], Stream, Bytes,
                      g_vph265State.Run.FrameBytes, Seg->FrameCount, Why, sizeof (Why));
      Test (Name, 0, Why);
    } else {
      Info ("h265e %s: the two passes are byte for byte the same (%llu byte(s), a different segment encoded in "
            "between)", Seg->Name, (unsigned long long)Bytes);
      Test (Name, 1, "");
    }
    free (Stream);
  }

  for (S = 0u; S < Count; S++) {
    free (g_vph265Pass1[S]);
    g_vph265Pass1[S] = NULL;
  }
  free (g_vph265State.Stream);
  g_vph265State.Stream    = NULL;
  g_vph265State.StreamCap = 0u;
  VpkDown (A);
  VpkAdapterClose (A);
}

/* ---- -dump 的 HEVC 段 -------------------------------------------------------------------------------------------- */

/* 一段在假地址上的八块：按这一段里最大的那一帧摆放，返回 1 = 地址都在上限之下。次序与 H.264 一支相同，末尾
   多两份同位运动矢量缓冲。 */
static int
Vph265DumpPlaces (const VPC_PLAN_SEGMENT *Seg, const VPH265_BLOCKS *Sizes, VPH265_PLACES *P, uint8_t **StreamCpu,
                  char *Why, size_t Cap)
{
  uint64_t Cursor = VPH_DUMP_BASE;
  uint32_t I;

  memset (P, 0, sizeof (*P));
  *StreamCpu = NULL;
  P->Src = Cursor;
  Cursor += VphAlignUp (Sizes->SrcBytes, VPK_PAGE_BYTES);
  P->Stream = Cursor;
  P->StreamCap = (uint32_t)Sizes->StreamBytes;
  Cursor += VphAlignUp (Sizes->StreamBytes, VPK_PAGE_BYTES);
  for (I = 0u; I < 2u; I++) {
    P->Recn[I] = Cursor;
    Cursor += VphAlignUp (Sizes->RecnBytes, VPK_PAGE_BYTES);
  }
  for (I = 0u; I < 2u; I++) {
    P->Thumb[I] = Cursor;
    Cursor += VphAlignUp (Sizes->ThumbBytes, VPK_PAGE_BYTES);
  }
  for (I = 0u; I < 2u; I++) {
    P->Cmv[I] = Cursor;
    Cursor += VphAlignUp (Sizes->CmvBytes, VPK_PAGE_BYTES);
  }
  if (Cursor >= VPK_TOP_ADDRESS) {
    snprintf (Why, Cap, "%s: the fake addresses run past 0xFFE00000", Seg->Name);
    return 0;
  }
  *StreamCpu = (uint8_t *)calloc (1u, (size_t)P->StreamCap);
  if (*StreamCpu == NULL) {
    snprintf (Why, Cap, "%s: calloc(%u) failed for the CPU side of the stream buffer", Seg->Name, P->StreamCap);
    return 0;
  }
  P->StreamCpu = *StreamCpu;
  return 1;
}

/*
 * -dump 的 HEVC 六段：按固定的假地址调库出每帧的写表，打印配置、参数集与写表条数，判条目数、地址条目数、
 * 0x3B4 与 0x3B8。段数与帧数累加进调用方的汇总（-dump 的汇总行把 H.264 与 HEVC 分开写）。C 数组只写 H.264
 * 的首段，这里不写。Regs 非 0 时每帧在条数行之后逐条打印写表。返回时 *Ok 为 0 表示有一帧没出成。
 */
static void
Vph265DumpRun (uint32_t *SegCount, uint32_t *FrameCount, uint32_t *EntryCount, uint32_t *AddressCount, int *Ok,
               int PrintRegs)
{
  VPC_PLAN_SEGMENT Segs[VPC_H265_SEG_MAX];
  VENC_H265_LAYOUT Layout[VPC_SEG_MAX_FRAMES];
  VPH265_BLOCKS    Sizes;
  VPH265_STATE    *S = &g_vph265State;
  char             Why[640];
  uint32_t         Count;
  uint32_t         Sx;
  uint32_t         I;

  memset (&g_vph265State, 0, sizeof (g_vph265State));
  Count = VpcH265SegmentPlan (Segs, VPC_H265_SEG_MAX);
  if (Count == 0u) {
    Info ("dump: the HEVC segment plan could not be built");
    *Ok = 0;
    return;
  }
  for (Sx = 0u; Sx < Count; Sx++) {
    const VPC_PLAN_SEGMENT *Seg = &Segs[Sx];
    VPH265_PLACES           P;
    uint8_t                *StreamCpu = NULL;

    memset (&Sizes, 0, sizeof (Sizes));
    if (Vph265SegLayouts (Seg, Layout, Why, sizeof (Why)) == 0) {
      Info ("dump: %s: %s", Seg->Name, Why);
      *Ok = 0;
      continue;
    }
    Vph265SegSizes (Seg, Layout, &Sizes);
    if (Vph265DumpPlaces (Seg, &Sizes, &P, &StreamCpu, Why, sizeof (Why)) == 0) {
      Info ("dump: %s: %s", Seg->Name, Why);
      *Ok = 0;
      continue;
    }
    memset (&S->Seq, 0, sizeof (S->Seq));
    (*SegCount)++;
    for (I = 0u; I < Seg->FrameCount; I++) {
      const VPC_PLAN_FRAME      *F = &Seg->Frame[I];
      VENC_H265_ENCODE           Enc;
      VENC_H265_BUILD_ERROR      BErr;
      VENC_H265_PS_REGS          Regs;
      VENC_H265_STATUS           St;
      VENC_H265_FINISH_ERROR     FErr;
      char                       Name[96];
      int                        FrameOk = 1;

      Vph265EncFill (Seg, F, &P, &Layout[I], S, VPH_DUMP_RESV_START, VPH_DUMP_RESV_SIZE, NULL, &Enc);
      snprintf (Name, sizeof (Name), "dump-%s-%u", Seg->Name, I);
      if (venc_h265_build (&Enc, &S->Out, &BErr) != VENC_H265_BUILD_OK) {
        Info ("dump: %s frame %u: the library refused %s = %u (%s)", Seg->Name, I,
              (BErr.Field != NULL) ? BErr.Field : "?", BErr.Value, venc_h265_build_reason_name (BErr.Code));
        Test (Name, 0, "the library refused the write table (see the INFO line above)");
        *Ok = 0;
        continue;
      }
      venc_h265_ps_regs (&S->Ps, &Regs);
      printf ("DUMP %s frame %u: %ux%u profile %u qp %u %s pattern %s stride %u; input %llu, stream %u, recn %llu, "
              "thumb %llu, cmv %llu byte(s)\n", Seg->Name, I, F->Width, F->Height, Seg->Profile, F->Qp,
              VpcPlanTypeName (F->FrameType), (Seg->Pattern == VPC_PATTERN_A) ? "A" : "B",
              Layout[I].StrideY, (unsigned long long)Layout[I].InputSize, P.StreamCap,
              (unsigned long long)Layout[I].RecnSize, (unsigned long long)Layout[I].ThumbSize,
              (unsigned long long)Layout[I].CmvSize);
      printf ("DUMP %s frame %u: vps %u + sps %u + pps %u byte(s), level %u, poc %u, nal %u, slice type %u, slice qp "
              "%u; coded %ux%u conf win right %u bottom %u\n", Seg->Name, I, S->Ps.VpsLen, S->Ps.SpsLen, S->Ps.PpsLen,
              S->Ps.LevelIdc, S->Out.Slice.PocLsb, S->Out.Slice.NalType, S->Out.Slice.SliceType, S->Out.Slice.Qp,
              S->Ps.PicWidthInLumaSamples, S->Ps.PicHeightInLumaSamples, S->Ps.ConfWinRight, S->Ps.ConfWinBottom);
      printf ("DUMP %s frame %u: entries %u addresses %u, 0x3B4 0x%08X, 0x3B8 0x%08X\n", Seg->Name, I,
              S->Out.EntryCount, S->Out.AddressCount, Regs.Sps, Regs.Pps);
      if (PrintRegs != 0) {
        VphDumpEntries (Seg->Name, I, S->Priv.Entry, S->Out.EntryCount);
      }
      if (S->Out.EntryCount != VPH265_WTAB_ENTRIES) {
        Info ("dump: %s frame %u: the write table has %u entries, want %u (every writable offset once)", Seg->Name, I,
              S->Out.EntryCount, VPH265_WTAB_ENTRIES);
        FrameOk = 0;
      }
      if ((S->Out.AddressCount == 0u) || (S->Out.AddressCount > VPH265_WTAB_ENTRIES)) {
        Info ("dump: %s frame %u: %u address entries, want 1..%u", Seg->Name, I, S->Out.AddressCount,
              VPH265_WTAB_ENTRIES);
        FrameOk = 0;
      }
      if (Regs.Sps != VPH265_REGS_SPS) {
        Info ("dump: %s frame %u: 0x3B4 is 0x%08X, want 0x%08X", Seg->Name, I, Regs.Sps, VPH265_REGS_SPS);
        FrameOk = 0;
      }
      if (Regs.Pps != VPH265_REGS_PPS) {
        Info ("dump: %s frame %u: 0x3B8 is 0x%08X, want 0x%08X", Seg->Name, I, Regs.Pps, VPH265_REGS_PPS);
        FrameOk = 0;
      }
      Test (Name, FrameOk, "the write table of this frame is not the one the plan expects (see the INFO lines above)");
      if (FrameOk == 0) {
        *Ok = 0;
      }
      *EntryCount   += S->Out.EntryCount;
      *AddressCount += S->Out.AddressCount;
      (*FrameCount)++;

      /* 序列状态按判定推进（与 -h265e 同一条路）：状态段的读数未知，用完成位与一个非 0 的长度代替——序列
         状态只看片头字段，与读数无关。 */
      St.Status      = 1u;
      St.StreamBytes = 1u;
      St.WritePtr    = 0u;
      St.StreamCap   = P.StreamCap;
      if (venc_h265_finish (&St, &S->Out, &S->Seq, &FErr) != VENC_H265_FINISH_OK) {
        Info ("dump: %s frame %u: the library rejected the state readings: %s", Seg->Name, I,
              venc_h265_finish_reason_name (FErr.Code));
        *Ok = 0;
      }
    }
    free (StreamCpu);
  }
  memset (&g_vph265State, 0, sizeof (g_vph265State));
}

#endif /* VENCPROBE_H265_H */
