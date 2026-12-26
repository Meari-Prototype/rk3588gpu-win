/*
 * vdecprobe_vp8.h：VP8 的 Host 解析与 -vp8 组（直接提交到 VDPU121 节点），以及 -dump 的 VP8 部分。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * Host 解析（纯逻辑段）：DXVA 规定帧头与跨帧状态由宿主维护，加速器只收 DXVA_PicParams_VP8、一项
 * DXVA_Slice_VPx_Short 与整帧码流（DXVA_VPx 规范第 4.2 节："The forward probability updates are accumulative"、
 * "Specify the corresponding MV decoding probability estimates for the current frame"）。本段用布尔解码器把
 * 第一分区的帧头走完，按 RFC 6386 第 20 节参考解码器（dixie.c 的 decode_frame 与各 decode_*_header）维护跨帧状态：
 *   - 关键帧把系数、运动矢量、亮度与色度模式四组概率复位成缺省值，分段与环路滤波的跨帧值清 0，三个参考都换成本帧；
 *   - refresh_entropy_probs 为 0 时，先存一份概率（在关键帧复位之后、读本帧更新之前），本帧解完再换回去；
 *   - 系数概率的更新与运动矢量概率的更新（7 位值 x 记作 x ? x << 1 : 1）累计进当前概率，DXVA 交累计后的值；
 *   - 参考更新的次序：先 copy_buffer_to_alternate，再 copy_buffer_to_golden（取已更新的 altref），再三个 refresh。
 *   与参考解码器不同的一处：mode_ref_lf_delta_update 时标志为 0 的那一项保留旧值（照 libvpx 的 vp8_decode_frame
 *   与 ffmpeg 的 update_lf_deltas；参考解码器写 0）。libvpx 的向量 MD5 由 libvpx 解出，以它为准。
 * 关键帧的 intra_16x16_prob、intra_chroma_prob 交帧间帧的缺省值（112、86、140、37 与 162、101、204）：关键帧的
 * 模式概率是固定表，加速器自带；帧间帧的缺省值在关键帧复位（ffmpeg vaapi_vp8.c 与 GStreamer 的 VP8 解析同一做法）。
 * 关键帧的三个参考号写 0x7F（DXVA 的"无效"），寄存器库与前端都不核无效号。
 *
 * 布尔解码器照 MPP 的 vp8hwdBoolStart / vp8hwdDecodeBool（32 位窗口、先读 4 字节）：帧头结束时已移出的位数
 * Shifts、窗口高 8 位 Value 与 Range 正是硬件续读控制分区要的三项，寄存器库用同一算法另走一遍，-vp8 与 -dump
 * 逐帧核对两边相同（不同说明本段的帧头走读与库不一致，DXVA 的内容不可信）。
 *
 * 表面：每段 VP8H_SURFACES 块原生缓冲，当前帧取三个参考都没有用的最小号（三个参考至多占三块）。
 *
 * -vp8 组（设备段）：自制码流 vp8-own-001～018 每段前 10 帧（vdecprobe_vp8_vectors.h，由 vdecprobe_vp8_gen.py 交本机
 * ffmpeg 的 libvpx 编出）
 * → Host 解析造 DXVA → 寄存器库 vcodec_vp8_build（码流块、每帧的辅助块里的 1,208 字节概率表、解码器级的分段图、
 * 每个表面号一块原生缓冲）→ 在 VDPU121 节点的上下文上提交（vdecprobe_vlunit.h）→ 读回原生缓冲，按 I420 三个平面
 * 逐行算 MD5（亮度取 Pitch 行距的前宽字节，色度把交织的 CbCr 拆成 U、V 两个平面），与生成脚本按 libvpx 的 .md5
 * 口径算出的逐显示帧摘要比。
 * 隐藏帧（show_frame = 0）提交但不比输出。每帧一行 TEST <段名>-<帧号>，判据五条与 vdecprobe_vlunit.h 相同，另加
 * "Host 帧头走读与库的相同、库报的不符字段为空"。一段里某帧失败后，本段其余各帧的参考已不成立，各写一行
 * FAIL 说明跳过。
 *
 * 一致性码流的文件一侧（VP8H_FILE_SEG 与 Vp8dRunFile）：一段 IVF 文件按 VP80 拆帧，关键帧换了显示尺寸处另起
 * 子段，逐帧仍是上面那一条路径；判据换成逐帧清单与整段摘要（-md5、-md5all，口径见 vdecprobe_conf.h），
 * show_frame 为 0 的帧提交但不哈希、不占输出序号。建段由 vdecprobe_conflegacy.h 的 VclV8Build 做，这里只按段
 * 执行。
 *
 * 纯逻辑段只依赖 C 标准头、<windows.h>、<dxva.h>、vdecprobe_vp8_vectors.h、vdecprobe_av1.h 的 MD5 与
 * vdecprobe_conf.h 的对照口径（VDC_HASH、VDC_VERDICT、VDC_EXPECT）；
 * vdecprobe_test_conf_priv.h 定义 VDECPROBE_VP8_PURE 后只包含它做单测。设备段是 vdecprobe.c 的一部分：在
 * vdecprobe_vlunit.h 之后包含。
 */
#ifndef VDECPROBE_VP8_H
#define VDECPROBE_VP8_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <windows.h>
#include <dxva.h>

#include "vdecprobe_conf.h"        /* MD5 口径与逐帧清单、整段摘要的对照（VDC_HASH、VDC_VERDICT、VDC_EXPECT） */
#include "vdecprobe_vp8_vectors.h"

#define VP8H_SURFACES  4u      /* 每段的原生缓冲块数：当前帧加三个参考 */
#define VP8H_INVALID   0x7Fu   /* DXVA 的无效表面号 */

/* ---- 布尔解码器（MPP 同一算法） ------------------------------------------------------------------------------- */

typedef struct {
  const uint8_t *Buf;
  uint32_t       Len;
  uint32_t       Pos;      /* 下一个要读入窗口的字节 */
  uint32_t       Value;    /* 32 位窗口 */
  uint32_t       Range;
  uint32_t       Count;    /* 窗口低 8 位还能移出的位数 */
  uint32_t       Shifts;   /* 已移出的位数 */
} VP8H_BOOL;

static inline uint32_t
Vp8hByte (const VP8H_BOOL *B, uint32_t I)
{
  return (I < B->Len) ? B->Buf[I] : 0u;
}

static inline void
Vp8hBoolInit (VP8H_BOOL *B, const uint8_t *Buf, uint32_t Len)
{
  B->Buf = Buf;
  B->Len = Len;
  B->Value = (Vp8hByte (B, 0u) << 24) | (Vp8hByte (B, 1u) << 16) | (Vp8hByte (B, 2u) << 8) | Vp8hByte (B, 3u);
  B->Pos = 4u;
  B->Range = 255u;
  B->Count = 8u;
  B->Shifts = 0u;
}

static inline uint32_t
Vp8hBoolRead (VP8H_BOOL *B, uint32_t Prob)
{
  uint32_t Split = 1u + (((B->Range - 1u) * Prob) >> 8);
  uint32_t Big = Split << 24;
  uint32_t Bit;

  if (B->Value >= Big) {
    B->Range -= Split;
    B->Value -= Big;
    Bit = 1u;
  } else {
    B->Range = Split;
    Bit = 0u;
  }
  while (B->Range < 0x80u) {
    B->Range <<= 1;
    B->Value <<= 1;
    B->Shifts++;
    if (--B->Count == 0u) {
      B->Value |= Vp8hByte (B, B->Pos);
      B->Pos++;
      B->Count = 8u;
    }
  }
  return Bit;
}

static inline uint32_t
Vp8hBoolLiteral (VP8H_BOOL *B, uint32_t N)
{
  uint32_t V = 0u;

  while (N-- != 0u) {
    V = (V << 1) | Vp8hBoolRead (B, 128u);
  }
  return V;
}

/* 带标志的有符号数（RFC 6386 的 bool_maybe_get_int）：标志为 0 回 0；否则 N 位绝对值加一位符号（1 为负）。 */
static inline int32_t
Vp8hBoolMaybeSigned (VP8H_BOOL *B, uint32_t N, int *Present)
{
  int32_t V;

  if (Vp8hBoolRead (B, 128u) == 0u) {
    if (Present != NULL) {
      *Present = 0;
    }
    return 0;
  }
  if (Present != NULL) {
    *Present = 1;
  }
  V = (int32_t)Vp8hBoolLiteral (B, N);
  return (Vp8hBoolRead (B, 128u) != 0u) ? -V : V;
}

/* ---- 跨帧状态与一帧的解析结果 ------------------------------------------------------------------------------- */

typedef struct {
  uint8_t Coeff[4][8][3][11];
  uint8_t Mv[2][19];
  uint8_t YMode[4];
  uint8_t UvMode[3];
} VP8H_ENTROPY;

typedef struct {
  VP8H_ENTROPY Entropy;           /* 当前概率（累计的结果） */
  uint8_t      SegEnabled;
  uint8_t      SegAbs;
  int8_t       SegQuant[4];
  int8_t       SegLf[4];
  uint8_t      SegTree[3];
  uint8_t      LfDeltaEnabled;
  int8_t       RefDelta[4];
  int8_t       ModeDelta[4];
  uint8_t      ClampType;         /* 关键帧的 clamping_type，帧间帧沿用 */
  uint8_t      Last;              /* 三个参考的表面号；VP8H_INVALID = 没有 */
  uint8_t      Golden;
  uint8_t      AltRef;
  uint8_t      HaveKey;           /* 已解析过关键帧 */
  uint32_t     Width;
  uint32_t     Height;
} VP8H_STATE;

typedef struct {
  DXVA_PicParams_VP8   Pic;
  DXVA_Slice_VPx_Short Slice;
  uint32_t             KeyFrame;
  uint32_t             Version;
  uint32_t             ShowFrame;
  uint32_t             FirstPartSize;
  uint32_t             FirstPartOffset;   /* 关键帧 10、帧间帧 3 */
  uint32_t             HeaderBits;        /* 帧头结束时已移出的位数 */
  uint32_t             BoolValue;         /* 帧头结束时窗口的高 8 位 */
  uint32_t             BoolRange;
  uint32_t             Log2Parts;
  uint32_t             RefreshGolden;
  uint32_t             RefreshAlt;
  uint32_t             CopyGolden;        /* 0 不拷，1 取 last，2 取 altref */
  uint32_t             CopyAlt;           /* 0 不拷，1 取 last，2 取 golden */
  uint32_t             RefreshLast;
  uint32_t             RefreshEntropy;
  uint32_t             Current;           /* 本帧的表面号 */
  VP8H_ENTROPY         Saved;             /* RefreshEntropy 为 0 时本帧之前的概率 */
} VP8H_FRAME;

static inline void
Vp8hStateInit (VP8H_STATE *S)
{
  memset (S, 0, sizeof (*S));
  S->Last = VP8H_INVALID;
  S->Golden = VP8H_INVALID;
  S->AltRef = VP8H_INVALID;
}

/* 解析一帧，填 Out 的 DXVA 两个结构与帧头读数，并按本帧更新 S 里随帧头更新的跨帧值（分段、环路滤波、概率）。
   参考号与 refresh_entropy_probs 的还原在本帧提交之后由 Vp8hFinish 做。FrameNo 写进 StatusReportFeedbackNumber。
   回 1 = 成功；0 = 码流不成立，Why 写原因与位置。 */
static inline int
Vp8hParse (VP8H_STATE *S, const uint8_t *F, uint32_t Len, uint32_t FrameNo, VP8H_FRAME *Out, char *Why, size_t Cap)
{
  DXVA_PicParams_VP8 *P = &Out->Pic;
  VP8H_BOOL           B;
  uint32_t            Tag, I, J, K, L, Parts;
  uint32_t            YAcQi, SkipEnabled, SkipProb = 0u, ProbIntra = 0u, ProbLast = 0u, ProbGolden = 0u;
  uint32_t            FilterType, FilterLevel, Sharpness, LfUpdate = 0u, SegUpdateMap = 0u, SegUpdateData = 0u;
  uint32_t            SignGolden = 0u, SignAlt = 0u;
  int32_t             Dq[5];

  memset (Out, 0, sizeof (*Out));
  if (Len < 3u) {
    snprintf (Why, Cap, "frame of %u byte(s) is shorter than the 3-byte frame tag", (unsigned)(Len));
    return 0;
  }
  Tag = (uint32_t)F[0] | ((uint32_t)F[1] << 8) | ((uint32_t)F[2] << 16);
  Out->KeyFrame = ((Tag & 1u) == 0u) ? 1u : 0u;
  Out->Version = (Tag >> 1) & 7u;
  Out->ShowFrame = (Tag >> 4) & 1u;
  Out->FirstPartSize = Tag >> 5;
  Out->FirstPartOffset = (Out->KeyFrame != 0u) ? 10u : 3u;
  if (Out->Version > 3u) {
    snprintf (Why, Cap, "frame tag version %u is above 3 (RFC 6386 defines 0..3)", (unsigned)(Out->Version));
    return 0;
  }
  if (Out->KeyFrame != 0u) {
    if ((Len < 10u) || (F[3] != 0x9Du) || (F[4] != 0x01u) || (F[5] != 0x2Au)) {
      snprintf (Why, Cap, "key frame of %u byte(s) has no 9D 01 2A start code at byte 3", (unsigned)(Len));
      return 0;
    }
    S->Width = ((uint32_t)F[6] | ((uint32_t)F[7] << 8)) & 0x3FFFu;
    S->Height = ((uint32_t)F[8] | ((uint32_t)F[9] << 8)) & 0x3FFFu;
  } else if (S->HaveKey == 0u) {
    snprintf (Why, Cap, "inter frame %u comes before any key frame", (unsigned)(FrameNo));
    return 0;
  }
  if ((Out->FirstPartSize == 0u) || ((uint64_t)Out->FirstPartOffset + Out->FirstPartSize > Len)) {
    snprintf (Why, Cap, "first partition size %u does not fit the frame of %u byte(s)", (unsigned)(Out->FirstPartSize), (unsigned)(Len));
    return 0;
  }
  Vp8hBoolInit (&B, F + Out->FirstPartOffset, Out->FirstPartSize);

  if (Out->KeyFrame != 0u) {
    (void)Vp8hBoolLiteral (&B, 1u);                   /* color_space：RFC 6386 只定义 0 */
    S->ClampType = (uint8_t)Vp8hBoolLiteral (&B, 1u);
    S->SegEnabled = 0u;
    S->SegAbs = 0u;
    memset (S->SegQuant, 0, sizeof (S->SegQuant));
    memset (S->SegLf, 0, sizeof (S->SegLf));
    memset (S->SegTree, 0, sizeof (S->SegTree));
    S->LfDeltaEnabled = 0u;
    memset (S->RefDelta, 0, sizeof (S->RefDelta));
    memset (S->ModeDelta, 0, sizeof (S->ModeDelta));
  }

  /* 分段（RFC 6386 第 9.3 节）：更新数据时标志为 0 的项写 0；更新分段图时三支概率缺省 255。 */
  S->SegEnabled = (uint8_t)Vp8hBoolLiteral (&B, 1u);
  if (S->SegEnabled != 0u) {
    SegUpdateMap = Vp8hBoolLiteral (&B, 1u);
    SegUpdateData = Vp8hBoolLiteral (&B, 1u);
    if (SegUpdateData != 0u) {
      S->SegAbs = (uint8_t)Vp8hBoolLiteral (&B, 1u);
      for (I = 0u; I < 4u; I++) {
        S->SegQuant[I] = (int8_t)Vp8hBoolMaybeSigned (&B, 7u, NULL);
      }
      for (I = 0u; I < 4u; I++) {
        S->SegLf[I] = (int8_t)Vp8hBoolMaybeSigned (&B, 6u, NULL);
      }
    }
    if (SegUpdateMap != 0u) {
      for (I = 0u; I < 3u; I++) {
        S->SegTree[I] = (Vp8hBoolLiteral (&B, 1u) != 0u) ? (uint8_t)Vp8hBoolLiteral (&B, 8u) : 255u;
      }
    }
  }

  /* 环路滤波（第 9.6 节）：差值更新时标志为 0 的项保留旧值。 */
  FilterType = Vp8hBoolLiteral (&B, 1u);
  FilterLevel = Vp8hBoolLiteral (&B, 6u);
  Sharpness = Vp8hBoolLiteral (&B, 3u);
  S->LfDeltaEnabled = (uint8_t)Vp8hBoolLiteral (&B, 1u);
  if (S->LfDeltaEnabled != 0u) {
    LfUpdate = Vp8hBoolLiteral (&B, 1u);
    if (LfUpdate != 0u) {
      for (I = 0u; I < 8u; I++) {
        int     Present = 0;
        int32_t V = Vp8hBoolMaybeSigned (&B, 6u, &Present);

        if (Present != 0) {
          if (I < 4u) {
            S->RefDelta[I] = (int8_t)V;
          } else {
            S->ModeDelta[I - 4u] = (int8_t)V;
          }
        }
      }
    }
  }

  /* DCT 分区数（第 9.5 节）：分区大小表在第一分区之后，每项 3 字节。 */
  Out->Log2Parts = Vp8hBoolLiteral (&B, 2u);
  Parts = 1u << Out->Log2Parts;
  if ((uint64_t)Out->FirstPartOffset + Out->FirstPartSize + 3u * (Parts - 1u) > Len) {
    snprintf (Why, Cap, "the partition size table of %u partition(s) runs past the frame of %u byte(s)", (unsigned)(Parts), (unsigned)(Len));
    return 0;
  }

  /* 量化（第 9.6 节）。 */
  YAcQi = Vp8hBoolLiteral (&B, 7u);
  for (I = 0u; I < 5u; I++) {
    Dq[I] = Vp8hBoolMaybeSigned (&B, 4u, NULL);
  }

  /* 参考更新（第 9.7、9.8 节）。 */
  if (Out->KeyFrame != 0u) {
    Out->RefreshGolden = 1u;
    Out->RefreshAlt = 1u;
    Out->RefreshEntropy = Vp8hBoolLiteral (&B, 1u);
    Out->RefreshLast = 1u;
  } else {
    Out->RefreshGolden = Vp8hBoolLiteral (&B, 1u);
    Out->RefreshAlt = Vp8hBoolLiteral (&B, 1u);
    Out->CopyGolden = (Out->RefreshGolden == 0u) ? Vp8hBoolLiteral (&B, 2u) : 0u;
    Out->CopyAlt = (Out->RefreshAlt == 0u) ? Vp8hBoolLiteral (&B, 2u) : 0u;
    SignGolden = Vp8hBoolLiteral (&B, 1u);
    SignAlt = Vp8hBoolLiteral (&B, 1u);
    Out->RefreshEntropy = Vp8hBoolLiteral (&B, 1u);
    Out->RefreshLast = Vp8hBoolLiteral (&B, 1u);
  }

  /* 概率（第 9.9～9.11、13.4、17.2 节）：关键帧先复位成缺省值；不保留本帧更新时先存一份。 */
  if (Out->KeyFrame != 0u) {
    static const uint8_t k_ymode[4] = { 112u, 86u, 140u, 37u };
    static const uint8_t k_uvmode[3] = { 162u, 101u, 204u };

    memcpy (S->Entropy.Coeff, VDV8_DEFAULT_COEFF_PROBS, sizeof (S->Entropy.Coeff));
    memcpy (S->Entropy.Mv, VDV8_DEFAULT_MV_PROBS, sizeof (S->Entropy.Mv));
    memcpy (S->Entropy.YMode, k_ymode, sizeof (k_ymode));
    memcpy (S->Entropy.UvMode, k_uvmode, sizeof (k_uvmode));
  }
  if (Out->RefreshEntropy == 0u) {
    Out->Saved = S->Entropy;
  }
  for (I = 0u; I < 4u; I++) {
    for (J = 0u; J < 8u; J++) {
      for (K = 0u; K < 3u; K++) {
        for (L = 0u; L < 11u; L++) {
          if (Vp8hBoolRead (&B, VDV8_COEFF_UPDATE_PROBS[I][J][K][L]) != 0u) {
            S->Entropy.Coeff[I][J][K][L] = (uint8_t)Vp8hBoolLiteral (&B, 8u);
          }
        }
      }
    }
  }
  SkipEnabled = Vp8hBoolLiteral (&B, 1u);
  if (SkipEnabled != 0u) {
    SkipProb = Vp8hBoolLiteral (&B, 8u);
  }
  if (Out->KeyFrame == 0u) {
    ProbIntra = Vp8hBoolLiteral (&B, 8u);
    ProbLast = Vp8hBoolLiteral (&B, 8u);
    ProbGolden = Vp8hBoolLiteral (&B, 8u);
    if (Vp8hBoolLiteral (&B, 1u) != 0u) {
      for (I = 0u; I < 4u; I++) {
        S->Entropy.YMode[I] = (uint8_t)Vp8hBoolLiteral (&B, 8u);
      }
    }
    if (Vp8hBoolLiteral (&B, 1u) != 0u) {
      for (I = 0u; I < 3u; I++) {
        S->Entropy.UvMode[I] = (uint8_t)Vp8hBoolLiteral (&B, 8u);
      }
    }
    for (I = 0u; I < 2u; I++) {
      for (J = 0u; J < 19u; J++) {
        if (Vp8hBoolRead (&B, VDV8_MV_UPDATE_PROBS[I][J]) != 0u) {
          uint32_t X = Vp8hBoolLiteral (&B, 7u);

          S->Entropy.Mv[I][J] = (uint8_t)((X != 0u) ? (X << 1) : 1u);
        }
      }
    }
  }
  /* 帧头到此结束（MPP 与 ffmpeg 在同一处记布尔解码器的状态）。读过第一分区的末尾说明码流不成立。 */
  Out->HeaderBits = B.Shifts;
  Out->BoolValue = (B.Value >> 24) & 0xFFu;
  Out->BoolRange = B.Range & 0xFFu;
  if (B.Pos > Out->FirstPartSize + 4u) {
    snprintf (Why, Cap, "the frame header walk read %u byte(s) of a %u-byte first partition", (unsigned)(B.Pos - 4u), (unsigned)(Out->FirstPartSize));
    return 0;
  }

  /* 当前表面：三个参考都没用的最小号。 */
  for (Out->Current = 0u; Out->Current < VP8H_SURFACES; Out->Current++) {
    if ((Out->KeyFrame != 0u) ||
        ((Out->Current != S->Last) && (Out->Current != S->Golden) && (Out->Current != S->AltRef))) {
      break;
    }
  }

  /* DXVA_PicParams_VP8（字段语义见 DXVA_VPx 规范第 4.2 节）。 */
  P->first_part_size = Out->FirstPartSize;
  P->width = S->Width;
  P->height = S->Height;
  P->CurrPic.bPicEntry = (UCHAR)Out->Current;
  P->frame_type = (Out->KeyFrame != 0u) ? 0u : 1u;
  P->version = (UCHAR)Out->Version;
  P->show_frame = (UCHAR)Out->ShowFrame;
  P->clamp_type = S->ClampType;
  P->stVP8Segments.segmentation_enabled = S->SegEnabled;
  P->stVP8Segments.update_mb_segmentation_map = (UCHAR)SegUpdateMap;
  P->stVP8Segments.update_mb_segmentation_data = (UCHAR)SegUpdateData;
  P->stVP8Segments.mb_segement_abs_delta = S->SegAbs;
  for (I = 0u; I < 4u; I++) {
    P->stVP8Segments.segment_feature_data[0][I] = S->SegQuant[I];
    P->stVP8Segments.segment_feature_data[1][I] = S->SegLf[I];
  }
  memcpy (P->stVP8Segments.mb_segment_tree_probs, S->SegTree, 3u);
  P->filter_type = (UCHAR)FilterType;
  P->filter_level = (UCHAR)FilterLevel;
  P->sharpness_level = (UCHAR)Sharpness;
  P->mode_ref_lf_delta_enabled = S->LfDeltaEnabled;
  P->mode_ref_lf_delta_update = (UCHAR)LfUpdate;
  memcpy (P->ref_lf_deltas, S->RefDelta, 4u);
  memcpy (P->mode_lf_deltas, S->ModeDelta, 4u);
  P->log2_nbr_of_dct_partitions = (UCHAR)Out->Log2Parts;
  P->base_qindex = (UCHAR)YAcQi;
  P->y1dc_delta_q = (CHAR)Dq[0];
  P->y2dc_delta_q = (CHAR)Dq[1];
  P->y2ac_delta_q = (CHAR)Dq[2];
  P->uvdc_delta_q = (CHAR)Dq[3];
  P->uvac_delta_q = (CHAR)Dq[4];
  P->alt_fb_idx.bPicEntry = (UCHAR)((Out->KeyFrame != 0u) ? VP8H_INVALID : S->AltRef);
  P->gld_fb_idx.bPicEntry = (UCHAR)((Out->KeyFrame != 0u) ? VP8H_INVALID : S->Golden);
  P->lst_fb_idx.bPicEntry = (UCHAR)((Out->KeyFrame != 0u) ? VP8H_INVALID : S->Last);
  P->ref_frame_sign_bias_golden = (UCHAR)SignGolden;
  P->ref_frame_sign_bias_altref = (UCHAR)SignAlt;
  P->refresh_entropy_probs = (UCHAR)Out->RefreshEntropy;
  memcpy (P->vp8_coef_update_probs, S->Entropy.Coeff, sizeof (P->vp8_coef_update_probs));
  P->mb_no_coeff_skip = (UCHAR)SkipEnabled;
  P->prob_skip_false = (UCHAR)SkipProb;
  P->prob_intra = (UCHAR)ProbIntra;
  P->prob_last = (UCHAR)ProbLast;
  P->prob_golden = (UCHAR)ProbGolden;
  memcpy (P->intra_16x16_prob, S->Entropy.YMode, 4u);
  memcpy (P->intra_chroma_prob, S->Entropy.UvMode, 3u);
  memcpy (P->vp8_mv_update_probs, S->Entropy.Mv, sizeof (P->vp8_mv_update_probs));
  P->StatusReportFeedbackNumber = FrameNo + 1u;
  Out->Slice.BSNALunitDataLocation = 0u;
  Out->Slice.SliceBytesInBuffer = Len;
  Out->Slice.wBadSliceChopping = 0u;
  return 1;
}

/* 本帧提交之后：refresh_entropy_probs 为 0 时换回本帧之前的概率；按 RFC 6386 参考解码器的次序更新三个参考。 */
static inline void
Vp8hFinish (VP8H_STATE *S, const VP8H_FRAME *Fr)
{
  uint8_t Cur = (uint8_t)Fr->Current;

  if (Fr->RefreshEntropy == 0u) {
    S->Entropy = Fr->Saved;
  }
  if (Fr->CopyAlt == 1u) {
    S->AltRef = S->Last;
  } else if (Fr->CopyAlt == 2u) {
    S->AltRef = S->Golden;
  }
  if (Fr->CopyGolden == 1u) {
    S->Golden = S->Last;
  } else if (Fr->CopyGolden == 2u) {
    S->Golden = S->AltRef;
  }
  if (Fr->RefreshGolden != 0u) {
    S->Golden = Cur;
  }
  if (Fr->RefreshAlt != 0u) {
    S->AltRef = Cur;
  }
  if (Fr->RefreshLast != 0u) {
    S->Last = Cur;
  }
  if (Fr->KeyFrame != 0u) {
    S->HaveKey = 1u;
  }
}

/* 按 libvpx 的口径算一帧的 MD5：VDPU121 原生布局（亮度 Pitch 行距，色度交织的 CbCr 紧接在 ChromaOffset，行距同为
   Pitch）拆成 I420 的 Y、U、V，每个平面逐行喂可见宽度的字节（色度宽高为 (W + 1) / 2、(H + 1) / 2）。 */
static inline void
Vp8hI420Md5 (const uint8_t *Native, uint32_t Pitch, uint32_t ChromaOffset, uint32_t W, uint32_t H,
             char Hex[VPA_MD5_HEX_BYTES])
{
  VPA_MD5  M;
  uint8_t  Row[2048];
  uint8_t  Digest[VPA_MD5_DIGEST_BYTES];
  uint32_t Cw = (W + 1u) / 2u;
  uint32_t Ch = (H + 1u) / 2u;
  uint32_t Y, X, Plane;

  VpaMd5Init (&M);
  for (Y = 0u; Y < H; Y++) {
    VpaMd5Update (&M, Native + (size_t)Y * Pitch, W);
  }
  for (Plane = 0u; Plane < 2u; Plane++) {
    for (Y = 0u; Y < Ch; Y++) {
      const uint8_t *Src = Native + ChromaOffset + (size_t)Y * Pitch;

      for (X = 0u; (X < Cw) && (X < sizeof (Row)); X++) {
        Row[X] = Src[2u * X + Plane];
      }
      VpaMd5Update (&M, Row, (Cw < sizeof (Row)) ? Cw : sizeof (Row));
    }
  }
  VpaMd5Final (&M, Digest);
  VpaMd5Hex (Digest, Hex);
}

/* ---- 文件一侧的段：一段 IVF 文件的逐帧表与子段 --------------------------------------------------------------- */

/* 段名的长度上限（与 vdecprobe_conflegacy.h 的 VCL_NAME_MAX 同长）。 */
#define VP8H_NAME_MAX 128u

/* 一帧：Offset 是帧载荷在整段文件里的偏移，Bytes 是载荷的字节数（不含 12 字节的 IVF 帧头）；Sub 是子段号，
   Key 与 Show 是帧标记里的两项（Show 为 0 的帧要解码、不显示、不占输出序号）。 */
typedef struct {
  uint32_t Offset;
  uint32_t Bytes;
  uint32_t Sub;
  uint32_t Key;
  uint32_t Show;
} VP8H_FILE_FRAME;

/* 一个子段：关键帧换了显示尺寸时从这里另起。First 是第一帧的下标，Frames 是本子段的帧数，Width、Height 是
   那个关键帧头给的显示尺寸，StreamMax 是本子段最长的一帧的字节数（码流块按它分配）。 */
typedef struct {
  uint32_t First;
  uint32_t Frames;
  uint32_t Width;
  uint32_t Height;
  uint32_t StreamMax;
} VP8H_FILE_SUB;

/* 一段 IVF 文件。Ivf 指向调用方保留的文件字节，本结构不释放；Width、Height 是 IVF 文件头声明的显示尺寸
   （CONF 与 CONF-SCAN 的 size 取它，子段的尺寸另取关键帧头），Frames 是帧数（含不显示的帧），Output 是显示
   帧数，Sub 是子段表（SubSegments 项）。帧表与子段表由建段函数分配、由释放函数释放。 */
typedef struct {
  char             Name[VP8H_NAME_MAX];
  const uint8_t   *Ivf;
  size_t           IvfBytes;
  uint32_t         Width;
  uint32_t         Height;
  uint32_t         Frames;
  uint32_t         Output;
  uint32_t         SubSegments;
  VP8H_FILE_FRAME *Frame;
  VP8H_FILE_SUB   *Sub;
} VP8H_FILE_SEG;

#ifndef VDECPROBE_VP8_PURE
/* ============================================================================================================
 * 设备段：-vp8 组与 -dump 的 VP8 部分
 * ========================================================================================================= */

#include "vcodec_vp8.h"

/* -dump 的假地址：码流 0x20000000、概率表 0x20100000、分段图 0x20200000、原生缓冲从 0x21000000 起每块 4 MiB。 */
#define VPD8_DUMP_STREAM  0x20000000u
#define VPD8_DUMP_AUX     0x20100000u
#define VPD8_DUMP_SEGMAP  0x20200000u
#define VPD8_DUMP_SURF    0x21000000u
#define VPD8_DUMP_SURF_SZ 0x00400000u

/* -mem：概率表的地址寄存器（寄存器 61 的字节偏移）。 */
#define VPD8_MEM_REG_PROB 0x0F4u

/* 一段的解码缓冲：码流块、每帧的辅助块（概率表在偏移 0）、解码器级的分段图、VP8H_SURFACES 块原生缓冲。 */
typedef struct {
  VPD_BLOCK              Stream;
  VPD_BLOCK              Aux;
  VPD_BLOCK              Segmap;
  VPD_BLOCK              Surf[VP8H_SURFACES];
  VCODEC_VDPU121_SURFACE Surfaces[VCODEC_VDPU121_MAX_SURFACES];
  VCODEC_VDPU121_LAYOUT  L;
} VP8D_BUF;

static void
Vp8dBufFree (APP *A, VP8D_BUF *D)
{
  uint32_t I;

  for (I = 0u; I < VP8H_SURFACES; I++) {
    VpdBlockDestroy (A, &D->Surf[I]);
  }
  VpdBlockDestroy (A, &D->Segmap);
  VpdBlockDestroy (A, &D->Aux);
  VpdBlockDestroy (A, &D->Stream);
  memset (D, 0, sizeof (*D));
}

/* 按段的尺寸与最长帧建缓冲。失败时 Why 写原因并回 0。 */
static int
Vp8dBufInit (APP *A, const VPU_UNIT *U, const VDV8_SEGMENT *Seg, VP8D_BUF *D, char *Why, size_t Cap)
{
  uint32_t I, MaxFrame = 0u, Code;

  memset (D, 0, sizeof (*D));
  Code = vcodec_vdpu121_layout (Seg->Width, Seg->Height, &D->L);
  if (Code != VCODEC_VDPU121_OK) {
    snprintf (Why, Cap, "vcodec_vdpu121_layout refused %ux%u (%s)", (unsigned)Seg->Width, (unsigned)Seg->Height,
              vcodec_vdpu121_reason_name (Code));
    return 0;
  }
  for (I = 0u; I < Seg->FrameCount; I++) {
    uint32_t Bytes = Seg->Off[I + 1u] - Seg->Off[I];

    MaxFrame = (Bytes > MaxFrame) ? Bytes : MaxFrame;
  }
  if ((VpdBlockCreate (A, MaxFrame + 64u, U->MinAddress, VPD_LABEL_STREAM, &D->Stream, "vp8 stream") == 0) ||
      (VpdBlockCreate (A, VPD_PAGE_BYTES, U->MinAddress, VPU_LABEL_AUX, &D->Aux, "vp8 probability block") == 0) ||
      (VpdBlockCreate (A, D->L.SegmapSize, U->MinAddress, VPU_LABEL_SEGMAP, &D->Segmap, "vp8 segment map") == 0)) {
    snprintf (Why, Cap, "a decode block could not be created (INFO above)");
    Vp8dBufFree (A, D);
    return 0;
  }
  for (I = 0u; I < VP8H_SURFACES; I++) {
    if (VpdBlockCreate (A, D->L.FrameSize, U->MinAddress, VPD_LABEL_SURFACE, &D->Surf[I], "vp8 native buffer") == 0) {
      snprintf (Why, Cap, "native buffer %u could not be created (INFO above)", (unsigned)I);
      Vp8dBufFree (A, D);
      return 0;
    }
    D->Surfaces[I].Luma = (uint32_t)D->Surf[I].Gpu;
  }
  memset (D->Segmap.Cpu, 0, (size_t)D->L.SegmapSize);
  Info ("%s: %ux%u: stream va=0x%llX size=%llu; probability block va=0x%llX; segment map va=0x%llX size=%u; %u native "
        "buffer(s) of %u bytes (pitch %u, chroma offset %u) from va=0x%llX", Seg->Name, (unsigned)Seg->Width,
        (unsigned)Seg->Height, (unsigned long long)D->Stream.Gpu, (unsigned long long)D->Stream.Bytes,
        (unsigned long long)D->Aux.Gpu, (unsigned long long)D->Segmap.Gpu, (unsigned)D->L.SegmapSize,
        (unsigned)VP8H_SURFACES, (unsigned)D->L.FrameSize, (unsigned)D->L.Pitch, (unsigned)D->L.ChromaOffset,
        (unsigned long long)D->Surf[0].Gpu);
  return 1;
}

/* 组库输入。码流、概率表、分段图与表面表的地址取 D；Stream 是码流的 CPU 副本（库只读）。 */
static void
Vp8dBuildIn (const VP8D_BUF *D, const VP8H_FRAME *Fr, uint32_t StreamGpu, const uint8_t *Stream, uint32_t Len,
             uint32_t ProbGpu, uint8_t *ProbCpu, uint32_t SegGpu, uint8_t *SegCpu, uint64_t ResvStart,
             uint64_t ResvSize, VCODEC_VP8_BUILD_IN *In)
{
  memset (In, 0, sizeof (*In));
  In->Pp = &Fr->Pic;
  In->Slice = &Fr->Slice;
  In->StreamGpu = StreamGpu;
  In->StreamCpu = Stream;
  In->StreamLength = Len;
  In->Surfaces = D->Surfaces;
  In->ProbGpu = ProbGpu;
  In->ProbCpu = ProbCpu;
  In->SegmapGpu = SegGpu;
  In->SegmapCpu = SegCpu;
  In->SegmapSize = D->L.SegmapSize;
  In->ResvStart = ResvStart;
  In->ResvSize = ResvSize;
}

/* Host 帧头走读与库的核对：两边的移出位数、窗口与区间相同，且库没有报不符字段。不同时 Why 写第一处。 */
static int
Vp8dHostAgrees (const VP8H_FRAME *Fr, const VCODEC_VP8_BUILD_OUT *Bo, char *Why, size_t Cap)
{
  if ((Bo->Hdr.HeaderBits != Fr->HeaderBits) || (Bo->Hdr.BoolValue != Fr->BoolValue) ||
      (Bo->Hdr.BoolRange != Fr->BoolRange)) {
    snprintf (Why, Cap, "the host frame header walk ends at bits=%u value=0x%02X range=0x%02X but the library's at "
              "bits=%u value=0x%02X range=0x%02X", (unsigned)Fr->HeaderBits, (unsigned)Fr->BoolValue,
              (unsigned)Fr->BoolRange, (unsigned)Bo->Hdr.HeaderBits, (unsigned)Bo->Hdr.BoolValue,
              (unsigned)Bo->Hdr.BoolRange);
    return 0;
  }
  if (Bo->Mismatch != NULL) {
    snprintf (Why, Cap, "the library reads %s = %u from the frame but the host DXVA has %u", Bo->Mismatch,
              (unsigned)Bo->MismatchHdr, (unsigned)Bo->MismatchDxva);
    return 0;
  }
  return 1;
}

/* 一段：逐帧解析、组库输入、提交、判定。Broken 为非 0 时（建缓冲失败或设备重建失败）本段每帧写 FAIL。 */
static void
Vp8dRunSegment (APP *A, VPU_UNIT *U, const VDV8_SEGMENT *Seg)
{
  VP8H_STATE S;
  VP8D_BUF   D;
  char       Why[512];
  char       Name[96];
  uint32_t   I, Shown = 0u;
  int        Broken = 0;
  int        Skip = -1;                 /* 本段第一帧失败的帧号；之后各帧不再提交 */

  if ((A->DeviceLost != 0) && (VpuRebuild (A, U, Seg->Name) == 0)) {
    snprintf (Why, sizeof (Why), "the device or the %s context could not be rebuilt after a device failure", U->Name);
    Broken = 1;
  }
  if ((Broken == 0) && (Vp8dBufInit (A, U, Seg, &D, Why, sizeof (Why)) == 0)) {
    Broken = 1;
  }
  Vp8hStateInit (&S);
  for (I = 0u; I < Seg->FrameCount; I++) {
    const uint8_t       *Frame = Seg->Data + Seg->Off[I];
    uint32_t             Len = Seg->Off[I + 1u] - Seg->Off[I];
    VP8H_FRAME           Fr;
    VCODEC_VP8_BUILD_IN  In;
    VCODEC_VP8_BUILD_OUT Bo;
    VCODEC_VP8_ERROR     Err;
    RKG_VID_SUB_PRIV     Sp;
    VPD_FRAME_RESULT     R;
    VPU_COUNT            Cb, Ca;
    char                 FrWhy[512];
    char                 Md5[VPA_MD5_HEX_BYTES];
    uint32_t             Code, G;
    int                  Ok;

    snprintf (Name, sizeof (Name), "%s-%u", Seg->Name, (unsigned)I);
    if (Broken != 0) {
      Test (Name, 0, Why);
      continue;
    }
    if (Skip >= 0) {
      snprintf (FrWhy, sizeof (FrWhy), "not submitted: frame %d of this segment failed, the references are not valid", Skip);
      Test (Name, 0, FrWhy);
      continue;
    }
    if (Vp8hParse (&S, Frame, Len, I, &Fr, FrWhy, sizeof (FrWhy)) == 0) {
      Test (Name, 0, FrWhy);
      Skip = (int)I;
      continue;
    }
    memcpy (D.Stream.Cpu, Frame, Len);
    memset ((uint8_t *)D.Stream.Cpu + Len, 0, 64u);
    memset (D.Surf[Fr.Current].Cpu, VPD_FILL_BYTE, (size_t)D.L.FrameSize);
    Vp8dBuildIn (&D, &Fr, (uint32_t)D.Stream.Gpu, Frame, Len, (uint32_t)D.Aux.Gpu, (uint8_t *)D.Aux.Cpu,
                 (uint32_t)D.Segmap.Gpu, (uint8_t *)D.Segmap.Cpu, U->ResvStart, U->ResvSize, &In);
    memset (&Bo, 0, sizeof (Bo));
    memset (&Err, 0, sizeof (Err));
    memset (&Sp, 0, sizeof (Sp));
    Code = vcodec_vp8_build (&In, &Sp, &Bo, &Err);
    if (Code != VCODEC_VP8_OK) {
      snprintf (FrWhy, sizeof (FrWhy), "vcodec_vp8_build refused %s = %u (%s, reg 0x%X, sub-code %u)",
                (Err.Field != NULL) ? Err.Field : "?", (unsigned)Err.Value, vcodec_vp8_reason_name (Err.Code),
                (unsigned)Err.Reg, (unsigned)Err.SubCode);
      Test (Name, 0, FrWhy);
      Skip = (int)I;
      continue;
    }
    Info ("%s: %s v%u show=%u fps=%u parts=%u q=%u lf=%u/%u seg=%u/%u/%u refresh g%u a%u l%u e%u copy g%u a%u; surface %u "
          "(last %u golden %u altref %u); header bits=%u value=0x%02X range=0x%02X; entries=%u", Name,
          (Fr.KeyFrame != 0u) ? "key" : "inter", (unsigned)Fr.Version, (unsigned)Fr.ShowFrame,
          (unsigned)Fr.FirstPartSize, 1u << Fr.Log2Parts, (unsigned)Fr.Pic.base_qindex, (unsigned)Fr.Pic.filter_type,
          (unsigned)Fr.Pic.filter_level, (unsigned)Fr.Pic.stVP8Segments.segmentation_enabled,
          (unsigned)Fr.Pic.stVP8Segments.update_mb_segmentation_map,
          (unsigned)Fr.Pic.stVP8Segments.update_mb_segmentation_data, (unsigned)Fr.RefreshGolden,
          (unsigned)Fr.RefreshAlt, (unsigned)Fr.RefreshLast, (unsigned)Fr.RefreshEntropy, (unsigned)Fr.CopyGolden,
          (unsigned)Fr.CopyAlt, (unsigned)Fr.Current, (unsigned)Fr.Pic.lst_fb_idx.Index7Bits,
          (unsigned)Fr.Pic.gld_fb_idx.Index7Bits, (unsigned)Fr.Pic.alt_fb_idx.Index7Bits, (unsigned)Fr.HeaderBits,
          (unsigned)Fr.BoolValue, (unsigned)Fr.BoolRange, (unsigned)Sp.Count);
    memset (&R, 0, sizeof (R));
    R.GuardOk = 1;
    (void)VpuRun (A, U, &Sp, &R, &Cb, &Ca);
    VpuRunInfo (Name, U, &R, &Cb, &Ca);
    if (R.FenceOk != 0) {
      R.GuardOk = VpdGuardCheck (&D.Stream, "stream", 0xFFFFFFFFu, &R) & VpdGuardCheck (&D.Aux, "aux", 0xFFFFFFFFu, &R) &
                  VpdGuardCheck (&D.Segmap, "segment map", 0xFFFFFFFFu, &R);
      for (G = 0u; G < VP8H_SURFACES; G++) {
        R.GuardOk = R.GuardOk & VpdGuardCheck (&D.Surf[G], "native buffer", G, &R);
      }
    }
    Ok = R.SubmitOk && R.FenceOk && R.StateOk && R.GuardOk;
    if (Ok == 0) {
      if (R.SubmitOk == 0 || R.FenceOk == 0 || R.StateOk == 0) {
        VpuRunWhy (U, &R, &Cb, &Ca, FrWhy, sizeof (FrWhy));
      } else {
        snprintf (FrWhy, sizeof (FrWhy), "the guard page after the %s block changed at byte %u (0x%02X) va=0x%llX",
                  (R.GuardBlock != NULL) ? R.GuardBlock : "?", (unsigned)R.GuardByte, (unsigned)R.GuardValue,
                  (unsigned long long)R.GuardGpu);
      }
    } else if (Vp8dHostAgrees (&Fr, &Bo, FrWhy, sizeof (FrWhy)) == 0) {
      Ok = 0;
    } else if (Fr.ShowFrame != 0u) {
      Vp8hI420Md5 ((const uint8_t *)D.Surf[Fr.Current].Cpu, D.L.Pitch, D.L.ChromaOffset, Seg->Width, Seg->Height, Md5);
      if (Shown >= Seg->Md5Count) {
        snprintf (FrWhy, sizeof (FrWhy), "display frame %u has no expected MD5 (the vector lists %u)", (unsigned)Shown,
                  (unsigned)Seg->Md5Count);
        Ok = 0;
      } else {
        Info ("%s: surface %u md5 %s expected %s", Name, (unsigned)Fr.Current, Md5, Seg->Md5[Shown]);
        if (strcmp (Md5, Seg->Md5[Shown]) != 0) {
          snprintf (FrWhy, sizeof (FrWhy), "display frame %u md5 %s differs from the libvpx md5 %s", (unsigned)Shown, Md5,
                    Seg->Md5[Shown]);
          Ok = 0;
        }
      }
    } else {
      Info ("%s: hidden frame submitted to surface %u; output not compared", Name, (unsigned)Fr.Current);
    }
    if (Fr.ShowFrame != 0u) {
      Shown++;
    }
    Test (Name, Ok, FrWhy);
    if ((R.SubmitOk == 0) || (R.FenceOk == 0) || (R.StateOk == 0)) {
      VpuWaitReset (A, Name);
      Skip = (int)I;
      continue;
    }
    Vp8hFinish (&S, &Fr);
  }
  if (Broken == 0) {
    Vp8dBufFree (A, &D);
  }
}

/* ============================================================================================================
 * 文件一侧：一段 IVF 文件的逐帧提交与读数（-vp8 -file）
 * ========================================================================================================= */

/* 一段的结论。Hash 同时算逐帧与整段的 MD5（vdecprobe_conf.h 的口径，与 libvpx 的 .md5 相同）；Verdict 按
   输出次序与 -md5 的清单对照、段末与 -md5all 的整段摘要对照；FirstBad 是第一张失败的输出帧（VDC_NO_INDEX
   表示没有），Why 是第一处失败的原因；Hidden 是 show_frame 为 0 的帧数（提交、不哈希、不占输出序号）。 */
typedef struct {
  VDC_HASH          Hash;
  VDC_VERDICT       Verdict;
  const VDC_EXPECT *Expect;
  const char       *Name;
  uint32_t          FirstBad;
  uint32_t          Hidden;
  char              Why[512];
} VP8D_FILE_RUN;

/* 一段的开始：整段 MD5 上下文清成初值，对照按两项参照的有无起步。 */
static void
Vp8dFileBegin (VP8D_FILE_RUN *Run, const VDC_EXPECT *Expect, const char *Name)
{
  memset (Run, 0, sizeof (*Run));
  Run->Expect = Expect;
  Run->Name = Name;
  Run->FirstBad = VDC_NO_INDEX;
  VdcHashInit (&Run->Hash);
  VdcVerdictBegin (&Run->Verdict, Expect);
}

/* 一处失败记进这一段的结论：只在第一处写原因与序号。 */
static void
Vp8dFileFail (VP8D_FILE_RUN *Run, uint32_t OutIndex, const char *Why)
{
  if (Run->FirstBad == VDC_NO_INDEX) {
    Run->FirstBad = OutIndex;
    snprintf (Run->Why, sizeof (Run->Why), "%s", (Why != NULL) ? Why : "the frame failed");
  }
}

/* 一个显示帧没算出摘要（没读回、或表面号越界）时仍按输出次序占一个序号：有 -md5 的清单时按不符记，
   没有清单时只数输出帧。与 vdecprobe_vp9dec.h 的 Vpd9FileNoDigest 同一口径。 */
static void
Vp8dFileNoDigest (VP8D_FILE_RUN *Run)
{
  Run->Verdict.OutputFrames++;
  if ((Run->Expect != NULL) && (Run->Expect->HasList != 0)) {
    Run->Verdict.FramesMatch = 0;
    if (Run->Verdict.FirstBad == VDC_NO_INDEX) {
      Run->Verdict.FirstBad = Run->Verdict.OutputFrames - 1u;
    }
  }
}

/* 一个原生缓冲的 I420 视图：亮度在缓冲起点，色度交织在 ChromaOffset（行距同为 Pitch）；宽高取这一帧所属
   子段的显示尺寸。摘要口径与 Vp8hI420Md5 相同，改用公共层的 VdcHashFrame 是为了同时算整段摘要。 */
static void
Vp8dFileView (const VP8D_BUF *D, uint32_t Surface, uint32_t Width, uint32_t Height, VDC_FRAME *F)
{
  const uint8_t *Base = (const uint8_t *)D->Surf[Surface].Cpu;

  F->Luma   = Base;
  F->Chroma = Base + (size_t)D->L.ChromaOffset;
  F->Stride = D->L.Pitch;
  F->Width  = Width;
  F->Height = Height;
  F->Layout = VDC_LAYOUT_NV12;
}

/* 一帧的摘要与清单同序号的一项对照。返回 1 = 相符或没有清单；不符、或输出帧比清单多时把原因写进 Why
   （对象是段名与输出序号，字段是两边的摘要或条数）。 */
static int
Vp8dFileCompare (const VP8D_FILE_RUN *Run, uint32_t OutIndex, const char *Hex, char *Why, size_t Cap)
{
  if ((Run->Expect == NULL) || (Run->Expect->HasList == 0)) {
    return 1;
  }
  if (OutIndex >= Run->Expect->Count) {
    snprintf (Why, Cap, "output frame %u has md5 %s, the -md5 list holds %u line(s)", (unsigned)OutIndex, Hex,
              (unsigned)Run->Expect->Count);
    return 0;
  }
  if (strcmp (Hex, Run->Expect->Entries[OutIndex].Hex) != 0) {
    snprintf (Why, Cap, "output frame %u md5 %s differs from the expected %s", (unsigned)OutIndex, Hex,
              Run->Expect->Entries[OutIndex].Hex);
    return 0;
  }
  return 1;
}

/*
 * 文件一段的一帧：与 Vp8dRunSegment 的循环体同一套解析、组库、提交、读回与五条判据，判据换成 -md5 的逐帧
 * 清单与 -md5all 的整段摘要。I 是这一帧在整段里的解码序号（TEST 行的帧号，跨子段连续），Sub 是它所属的
 * 子段（缓冲尺寸与最长帧取自子段）。返回 1 = 这一帧的五条判据与清单都过；返回 0 时 *Stop 为 1 表示这一帧
 * 没解出来（解析失败、库拒绝、提交或读回失败），本子段其余各帧的参考已不成立，不再提交。
 */
static int
Vp8dFileFrame (APP *A, VPU_UNIT *U, VP8D_BUF *D, VP8H_STATE *S, const VP8H_FILE_SEG *Seg, uint32_t Sub,
               uint32_t I, VP8D_FILE_RUN *Run, int *Stop)
{
  const VP8H_FILE_SUB   *SubSeg = &Seg->Sub[Sub];
  const VP8H_FILE_FRAME *F = &Seg->Frame[I];
  const uint8_t         *Frame = Seg->Ivf + F->Offset;
  uint32_t               Len = F->Bytes;
  VP8H_FRAME             Fr;
  VCODEC_VP8_BUILD_IN    In;
  VCODEC_VP8_BUILD_OUT   Bo;
  VCODEC_VP8_ERROR       Err;
  RKG_VID_SUB_PRIV       Sp;
  VPD_FRAME_RESULT       R;
  VPU_COUNT              Cb;
  VPU_COUNT              Ca;
  VDC_FRAME              View;
  uint8_t                Digest[VPA_MD5_DIGEST_BYTES];
  char                   Name[192];
  char                   Why[512];
  char                   Hex[VPA_MD5_HEX_BYTES];
  uint32_t               Code;
  uint32_t               G;
  uint32_t               OutIndex = Run->Verdict.OutputFrames;
  int                    Shown = (F->Show != 0u) ? 1 : 0;
  int                    Ok;

  *Stop = 0;
  snprintf (Name, sizeof (Name), "%s-%u", Seg->Name, (unsigned)I);
  Why[0] = '\0';
  if (Vp8hParse (S, Frame, Len, I, &Fr, Why, sizeof (Why)) == 0) {
    Test (Name, 0, Why);
    Vp8dFileFail (Run, OutIndex, Why);
    if (Shown != 0) {
      Vp8dFileNoDigest (Run);
    }
    *Stop = 1;
    return 0;
  }
  memcpy (D->Stream.Cpu, Frame, Len);
  memset ((uint8_t *)D->Stream.Cpu + Len, 0, 64u);
  memset (D->Surf[Fr.Current].Cpu, VPD_FILL_BYTE, (size_t)D->L.FrameSize);
  Vp8dBuildIn (D, &Fr, (uint32_t)D->Stream.Gpu, Frame, Len, (uint32_t)D->Aux.Gpu, (uint8_t *)D->Aux.Cpu,
               (uint32_t)D->Segmap.Gpu, (uint8_t *)D->Segmap.Cpu, U->ResvStart, U->ResvSize, &In);
  memset (&Bo, 0, sizeof (Bo));
  memset (&Err, 0, sizeof (Err));
  memset (&Sp, 0, sizeof (Sp));
  Code = vcodec_vp8_build (&In, &Sp, &Bo, &Err);
  if (Code != VCODEC_VP8_OK) {
    snprintf (Why, sizeof (Why), "vcodec_vp8_build refused %s = %u (%s, reg 0x%X, sub-code %u)",
              (Err.Field != NULL) ? Err.Field : "?", (unsigned)Err.Value, vcodec_vp8_reason_name (Err.Code),
              (unsigned)Err.Reg, (unsigned)Err.SubCode);
    Test (Name, 0, Why);
    Vp8dFileFail (Run, OutIndex, Why);
    if (Shown != 0) {
      Vp8dFileNoDigest (Run);
    }
    *Stop = 1;
    return 0;
  }
  Info ("%s: %s v%u show=%u fps=%u parts=%u q=%u lf=%u/%u seg=%u/%u/%u refresh g%u a%u l%u e%u copy g%u a%u; "
        "surface %u (last %u golden %u altref %u); header bits=%u value=0x%02X range=0x%02X; entries=%u", Name,
        (Fr.KeyFrame != 0u) ? "key" : "inter", (unsigned)Fr.Version, (unsigned)Fr.ShowFrame,
        (unsigned)Fr.FirstPartSize, 1u << Fr.Log2Parts, (unsigned)Fr.Pic.base_qindex, (unsigned)Fr.Pic.filter_type,
        (unsigned)Fr.Pic.filter_level, (unsigned)Fr.Pic.stVP8Segments.segmentation_enabled,
        (unsigned)Fr.Pic.stVP8Segments.update_mb_segmentation_map,
        (unsigned)Fr.Pic.stVP8Segments.update_mb_segmentation_data, (unsigned)Fr.RefreshGolden,
        (unsigned)Fr.RefreshAlt, (unsigned)Fr.RefreshLast, (unsigned)Fr.RefreshEntropy, (unsigned)Fr.CopyGolden,
        (unsigned)Fr.CopyAlt, (unsigned)Fr.Current, (unsigned)Fr.Pic.lst_fb_idx.Index7Bits,
        (unsigned)Fr.Pic.gld_fb_idx.Index7Bits, (unsigned)Fr.Pic.alt_fb_idx.Index7Bits, (unsigned)Fr.HeaderBits,
        (unsigned)Fr.BoolValue, (unsigned)Fr.BoolRange, (unsigned)Sp.Count);
  memset (&R, 0, sizeof (R));
  R.GuardOk = 1;
  (void)VpuRun (A, U, &Sp, &R, &Cb, &Ca);
  VpuRunInfo (Name, U, &R, &Cb, &Ca);
  if (R.FenceOk != 0) {
    R.GuardOk = VpdGuardCheck (&D->Stream, "stream", 0xFFFFFFFFu, &R) & VpdGuardCheck (&D->Aux, "aux", 0xFFFFFFFFu, &R) &
                VpdGuardCheck (&D->Segmap, "segment map", 0xFFFFFFFFu, &R);
    for (G = 0u; G < VP8H_SURFACES; G++) {
      R.GuardOk = R.GuardOk & VpdGuardCheck (&D->Surf[G], "native buffer", G, &R);
    }
  }
  Ok = R.SubmitOk && R.FenceOk && R.StateOk && R.GuardOk;
  if (Ok == 0) {
    *Stop = 1;
    if (R.SubmitOk == 0 || R.FenceOk == 0 || R.StateOk == 0) {
      VpuRunWhy (U, &R, &Cb, &Ca, Why, sizeof (Why));
    } else {
      snprintf (Why, sizeof (Why), "the guard page after the %s block changed at byte %u (0x%02X) va=0x%llX",
                (R.GuardBlock != NULL) ? R.GuardBlock : "?", (unsigned)R.GuardByte, (unsigned)R.GuardValue,
                (unsigned long long)R.GuardGpu);
    }
    if (Shown != 0) {
      Vp8dFileNoDigest (Run);
    }
  } else if (Vp8dHostAgrees (&Fr, &Bo, Why, sizeof (Why)) == 0) {
    Ok = 0;
    if (Shown != 0) {
      Vp8dFileNoDigest (Run);
    }
  } else if (Shown == 0) {
    Run->Hidden++;
    Info ("%s: hidden frame submitted to surface %u; output not hashed and takes no output index", Name,
          (unsigned)Fr.Current);
  } else {
    Vp8dFileView (D, Fr.Current, SubSeg->Width, SubSeg->Height, &View);
    VdcHashFrame (&Run->Hash, &View, Digest);
    VpaMd5Hex (Digest, Hex);
    Info ("%s: surface %u output %u md5 %s expected %s", Name, (unsigned)Fr.Current, (unsigned)OutIndex, Hex,
          ((Run->Expect != NULL) && (Run->Expect->HasList != 0) && (OutIndex < Run->Expect->Count))
          ? Run->Expect->Entries[OutIndex].Hex : "-");
    VdcVerdictFrame (&Run->Verdict, Run->Expect, Digest);
    if ((Run->Verdict.FirstBad == OutIndex) && (Run->Verdict.FirstBadInWhole != VDC_NO_INDEX)) {
      Info ("%s: conf: output frame %u equals expected frame %u", Seg->Name, (unsigned)OutIndex,
            (unsigned)Run->Verdict.FirstBadInWhole);
    }
    if (Vp8dFileCompare (Run, OutIndex, Hex, Why, sizeof (Why)) == 0) {
      Ok = 0;
    }
  }
  Test (Name, Ok, Why);
  if (Ok == 0) {
    Vp8dFileFail (Run, OutIndex, Why);
  }
  if ((R.SubmitOk == 0) || (R.FenceOk == 0) || (R.StateOk == 0)) {
    VpuWaitReset (A, Name);
  }
  Vp8hFinish (S, &Fr);
  return Ok;
}

/*
 * 文件一段的一个子段：按子段的尺寸建解码缓冲（上一个子段的缓冲先拆掉），再逐帧提交。子段里某帧没解出来
 * （解析失败、库拒绝、提交或读回失败）时，本子段其余各帧的参考已不成立，各写一行 FAIL 说明跳过；下一个
 * 子段从关键帧起、参考重新建立，仍照常执行。Broken 为非 0（设备重建失败或建缓冲失败）时本子段每帧写 FAIL。
 */
static void
Vp8dFileRunSeg (APP *A, VPU_UNIT *U, VP8H_STATE *S, const VP8H_FILE_SEG *Seg, uint32_t Sub, VP8D_FILE_RUN *Run)
{
  const VP8H_FILE_SUB *SubSeg = &Seg->Sub[Sub];
  VDV8_SEGMENT         View;
  uint32_t             Span[2];
  VP8D_BUF             D;
  char                 Name[192];
  char                 Why[512];
  uint32_t             I;
  int                  Broken = 0;
  int                  Skip = -1;   /* 本子段第一帧没解出来的帧号；之后各帧不再提交 */

  Why[0] = '\0';
  if ((A->DeviceLost != 0) && (VpuRebuild (A, U, Seg->Name) == 0)) {
    snprintf (Why, sizeof (Why), "the device or the %s context could not be rebuilt after a device failure", U->Name);
    Broken = 1;
  }
  /* 建缓冲复用 Vp8dBufInit：它只按 Off 的差取最长帧。文件一侧的帧之间夹着 12 字节的 IVF 帧头，不能用
     一个连续的 Data 加 Off 表表示，因此给一项 {0, StreamMax}。 */
  Span[0] = 0u;
  Span[1] = SubSeg->StreamMax;
  memset (&View, 0, sizeof (View));
  View.Name       = Seg->Name;
  View.Width      = SubSeg->Width;
  View.Height     = SubSeg->Height;
  View.FrameCount = 1u;
  View.Off        = Span;
  if ((Broken == 0) && (Vp8dBufInit (A, U, &View, &D, Why, sizeof (Why)) == 0)) {
    Broken = 1;
  }
  for (I = 0u; I < SubSeg->Frames; I++) {
    uint32_t Index = SubSeg->First + I;
    int      Shown = (Seg->Frame[Index].Show != 0u) ? 1 : 0;
    int      Stop = 0;

    snprintf (Name, sizeof (Name), "%s-%u", Seg->Name, (unsigned)Index);
    if (Broken != 0) {
      /* 子段为 %ux%u 的缓冲建不起来：每一帧各写一行原因，不提交。 */
      Test (Name, 0, Why);
      if (Shown != 0) {
        Vp8dFileNoDigest (Run);
      }
      continue;
    }
    if (Skip >= 0) {
      snprintf (Why, sizeof (Why), "not submitted: frame %d of this sub-segment did not decode, the references are "
                "not valid (see that frame's line)", Skip);
      Test (Name, 0, Why);
      Vp8dFileFail (Run, Run->Verdict.OutputFrames, Why);
      if (Shown != 0) {
        Vp8dFileNoDigest (Run);
      }
      continue;
    }
    if (Vp8dFileFrame (A, U, &D, S, Seg, Sub, Index, Run, &Stop) == 0) {
      if (Stop != 0) {
        Skip = (int)I;
      }
    }
    if (A->DeviceLost != 0) {
      Info ("%s: the system put the device into the error state; the rest of %s is not submitted", Name, Seg->Name);
      if (Skip < 0) {
        Skip = (int)I;
      }
    }
  }
  if (Broken == 0) {
    Vp8dBufFree (A, &D);
  }
}

/* 一段收尾：整段上下文收尾，并按整段摘要判"对照规则"第 2 条。 */
static void
Vp8dFileRunEnd (VP8D_FILE_RUN *Run, uint8_t Digest[VPA_MD5_DIGEST_BYTES])
{
  VdcHashStreamFinal (&Run->Hash, Digest);
  VdcVerdictEnd (&Run->Verdict, Run->Expect, Digest);
}

/* -vp8 组：核对库与本段的更新概率表相同，在 VDPU121 节点上建上下文，逐段运行。 */
static void
RunVp8Group (APP *A)
{
  VPU_UNIT U;
  char     Why[512];
  uint32_t I;

  Test ("vp8-tables", memcmp (VDV8_COEFF_UPDATE_PROBS, vcodec_vp8_coeff_update_probs,
                              sizeof (VDV8_COEFF_UPDATE_PROBS)) == 0 &&
                      memcmp (VDV8_MV_UPDATE_PROBS, vcodec_vp8_mv_update_probs, sizeof (VDV8_MV_UPDATE_PROBS)) == 0,
        "the RFC 6386 update probability tables of the probe differ from the register library's");
  if (VpuBegin (A, &U, RKG_VID_SUB_UNIT_VDPU121, RKG_VID_NODE_NAME_STR_VDPU121, Why, sizeof (Why)) == 0) {
    Test ("vp8-context", 0, Why);
    return;
  }
  for (I = 0u; I < VDV8_SEGMENT_COUNT; I++) {
    Vp8dRunSegment (A, &U, &k_vdv8_segments[I]);
  }
  VpuEnd (A, &U);
}

/* -mem 的块图：码流、概率表辅助块、分段图与四块原生缓冲。块的大小是交给库的字节数：码流是这一段最长
   的一帧，概率表是概率表的长度，分段图与原生缓冲由库的原生布局给出。分段图由硬件在解码时写，只比
   地址偏移，不比内容。各块按地址升序，互不重叠。 */
static void
Vp8DumpBlocks (const VDV8_SEGMENT *Seg, const VP8D_BUF *D)
{
  char     BlockName[32];
  uint32_t MaxFrame = 0u;
  uint32_t F;

  for (F = 0u; F < Seg->FrameCount; F++) {
    uint32_t Bytes = Seg->Off[F + 1u] - Seg->Off[F];

    if (Bytes > MaxFrame) {
      MaxFrame = Bytes;
    }
  }
  VpMemMap (Seg->Name, "stream", VPD8_DUMP_STREAM, MaxFrame);
  VpMemMap (Seg->Name, "aux", VPD8_DUMP_AUX, VCODEC_VP8_PROBS_SIZE);
  VpMemMap (Seg->Name, "segmap", VPD8_DUMP_SEGMAP, D->L.SegmapSize);
  for (F = 0u; F < VP8H_SURFACES; F++) {
    snprintf (BlockName, sizeof (BlockName), "surface[%u]", (unsigned)F);
    VpMemMap (Seg->Name, BlockName, D->Surfaces[F].Luma, D->L.FrameSize);
  }
}

/* -dump 的 VP8 部分：不建设备，逐帧 Host 解析、按固定假地址调库，写一行 DUMP 摘要（帧头读数、写表条数、地址条数、
   整张写表与概率表的 CRC32）与一行 TEST dump-<段名>-<帧号>；库接受且 Host 与库一致时，再写一行 entries=/addresses=
   与逐条 entry（行形同 MPEG 部分，供对照台逐条比较）。库拒绝、Host 与库的帧头走读不同或库报不符字段时判 FAIL。
   不写 -c 的数据文件。回 0 = 有帧失败。 */
static int
Vp8DumpOpen (APP *A)
{
  static uint8_t Prob[VPD_PAGE_BYTES];
  static uint8_t Segmap[65536];
  uint32_t       I, F;
  int            AllOk = 1;

  for (I = 0u; I < VDV8_SEGMENT_COUNT; I++) {
    const VDV8_SEGMENT *Seg = &k_vdv8_segments[I];
    VP8H_STATE          S;
    VP8D_BUF            D;
    uint32_t            Code;

    memset (&D, 0, sizeof (D));
    Vp8hStateInit (&S);
    Code = vcodec_vdpu121_layout (Seg->Width, Seg->Height, &D.L);
    for (F = 0u; F < VP8H_SURFACES; F++) {
      D.Surfaces[F].Luma = VPD8_DUMP_SURF + F * VPD8_DUMP_SURF_SZ;
    }
    if (A->DumpMem != 0) {
      if (Code == VCODEC_VDPU121_OK) {
        Vp8DumpBlocks (Seg, &D);
      } else {
        /* 布局被拒：这一段没有块图。写一行原因（对象、调用、取值），理由的措辞与本文件的逐帧原因行相同。 */
        Info ("dump: %s: no block map; vcodec_vdpu121_layout refused %ux%u (%s)", Seg->Name, (unsigned)Seg->Width,
              (unsigned)Seg->Height, vcodec_vdpu121_reason_name (Code));
      }
    }
    for (F = 0u; F < Seg->FrameCount; F++) {
      const uint8_t       *Frame = Seg->Data + Seg->Off[F];
      uint32_t             Len = Seg->Off[F + 1u] - Seg->Off[F];
      VP8H_FRAME           Fr;
      VCODEC_VP8_BUILD_IN  In;
      VCODEC_VP8_BUILD_OUT Bo;
      VCODEC_VP8_ERROR     Err;
      RKG_VID_SUB_PRIV     Sp;
      char                 Name[96];
      char                 Why[512];
      uint32_t             E, Addr = 0u;
      int                  Ok = 1;

      snprintf (Name, sizeof (Name), "dump-%s-%u", Seg->Name, (unsigned)F);
      Why[0] = '\0';
      if (Code != VCODEC_VDPU121_OK) {
        snprintf (Why, sizeof (Why), "vcodec_vdpu121_layout refused %ux%u (%s)", (unsigned)Seg->Width,
                  (unsigned)Seg->Height, vcodec_vdpu121_reason_name (Code));
        Ok = 0;
      } else if (D.L.SegmapSize > sizeof (Segmap)) {
        snprintf (Why, sizeof (Why), "segment map of %u bytes is larger than the dump buffer", (unsigned)D.L.SegmapSize);
        Ok = 0;
      } else if (Vp8hParse (&S, Frame, Len, F, &Fr, Why, sizeof (Why)) == 0) {
        Ok = 0;
      } else {
        uint32_t Lc;

        Vp8dBuildIn (&D, &Fr, (uint32_t)VPD8_DUMP_STREAM, Frame, Len, (uint32_t)VPD8_DUMP_AUX, Prob,
                     (uint32_t)VPD8_DUMP_SEGMAP,
                     Segmap, 0u, 0u, &In);
        memset (&Bo, 0, sizeof (Bo));
        memset (&Err, 0, sizeof (Err));
        memset (&Sp, 0, sizeof (Sp));          /* 写表摘要的 CRC32 覆盖整块，条数之后的部分为 0 */
        Lc = vcodec_vp8_build (&In, &Sp, &Bo, &Err);
        if (Lc != VCODEC_VP8_OK) {
          snprintf (Why, sizeof (Why), "vcodec_vp8_build refused %s = %u (%s, reg 0x%X, sub-code %u)",
                    (Err.Field != NULL) ? Err.Field : "?", (unsigned)Err.Value, vcodec_vp8_reason_name (Err.Code),
                    (unsigned)Err.Reg, (unsigned)Err.SubCode);
          Ok = 0;
        } else {
          Ok = Vp8dHostAgrees (&Fr, &Bo, Why, sizeof (Why));
          for (E = 0u; E < Sp.Count; E++) {
            Addr += ((Sp.Entry[E].Flags & RKG_VID_REG_F_IOVA) != 0u) ? 1u : 0u;
          }
          printf ("DUMP %s frame %u: %ux%u %s v%u show=%u fps=%u parts=%u q=%u surface=%u refs l%u g%u a%u; header "
                  "bits=%u value=0x%02X range=0x%02X ctrl_bit=%u; entries=%u addresses=%u table crc=0x%08X prob "
                  "crc=0x%08X\n", Seg->Name, (unsigned)F, (unsigned)Seg->Width, (unsigned)Seg->Height,
                  (Fr.KeyFrame != 0u) ? "key" : "inter", (unsigned)Fr.Version, (unsigned)Fr.ShowFrame,
                  (unsigned)Fr.FirstPartSize, 1u << Fr.Log2Parts, (unsigned)Fr.Pic.base_qindex, (unsigned)Fr.Current,
                  (unsigned)Fr.Pic.lst_fb_idx.Index7Bits, (unsigned)Fr.Pic.gld_fb_idx.Index7Bits,
                  (unsigned)Fr.Pic.alt_fb_idx.Index7Bits, (unsigned)Fr.HeaderBits, (unsigned)Fr.BoolValue,
                  (unsigned)Fr.BoolRange, (unsigned)Bo.Hdr.CtrlBit, (unsigned)Sp.Count, (unsigned)Addr,
                  ~VpdCrcUpdate (~0u, (const uint8_t *)&Sp, sizeof (Sp)), ~VpdCrcUpdate (~0u, Prob, VCODEC_VP8_PROBS_SIZE));
          if (Ok != 0) {
            printf ("DUMP %s frame %u: entries=%u addresses=%u\n", Seg->Name, (unsigned)F, (unsigned)Sp.Count,
                    (unsigned)Addr);
            for (E = 0u; E < Sp.Count; E++) {
              printf ("DUMP %s frame %u: entry %u reg=0x%03X flags=0x%04X value=0x%08X\n", Seg->Name, (unsigned)F,
                      (unsigned)E, (unsigned)Sp.Entry[E].Reg, (unsigned)Sp.Entry[E].Flags,
                      (unsigned)Sp.Entry[E].Value);
            }
            if (A->DumpMem != 0) {
              uint32_t Value = VpMemRegValue (&Sp, VPD8_MEM_REG_PROB);

              if (Value != 0u) {
                VpMemTable (Seg->Name, F, "prob", VPD8_MEM_REG_PROB, Value - VPD8_DUMP_AUX, Prob,
                            VCODEC_VP8_PROBS_SIZE);
              }
            }
          }
        }
      }
      Test (Name, Ok, Why);
      AllOk = AllOk & Ok;
      if (Ok == 0) {
        break;
      }
      Vp8hFinish (&S, &Fr);
    }
  }
  return AllOk;
}

#endif /* VDECPROBE_VP8_PURE */

#endif /* VDECPROBE_VP8_H */
