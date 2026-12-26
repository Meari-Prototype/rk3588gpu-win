/*
 * vdecprobe_mpeg4.h：MPEG-4 Part 2 的主机侧解析（造 DXVA_PicParams_MPEG4_PART2 与片控制，纯逻辑）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * DXVA 的 MPEG-4 Part 2 VLD 配置要宿主解完 VOP 头：宿主读 VOS、VOL、GOV 与 VOP 头，填图像参数，片控制给出
 * 宏块数据从哪一位起；硬件从宏块数据起自己解，视频包头与 resync marker 也由硬件处理。本文件是探针一侧的这份
 * 宿主：逐个遍历一段基本流的 VOP，给出图像参数、一项片控制（整个 VOP 一片）、码流区间与参考关系，不访问设备、
 * 不调寄存器库。码流缓冲放这个 VOP 从起始码 00 00 01 B6 起到下一个起始码之前的全部字节，片控制的
 * dwSliceDataLocation 为 0、wMBbitOffset 是宏块数据起点自起始码第一个字节起的位数（寄存器库按
 * dwSliceDataLocation × 8 + bStartCodeBitOffset + wMBbitOffset 取宏块数据的位号）。
 *
 * 语法照 ISO/IEC 14496-2 第 6.2 节；时间与 B-VOP 的两个距离照 ffmpeg 的 mpeg4 解码器
 * （ext-src\ffmpeg-libavcodec\libavcodec\mpeg4videodec.c 的 decode_vop_header、mpeg4_decode_gop_header）：
 *   - 非 B 的 VOP：time_base 加上 modulo_time_base 的个数，time = time_base × vop_time_increment_resolution +
 *     vop_time_increment，pp_time = time − 上一个非 B 的 time。vop_coded = 0 的 VOP（N-VOP）同样走这一步。
 *   - B-VOP：time 按上一个非 B 之前的 time_base 算，pb_time = pp_time − (上一个非 B 的 time − time)；
 *     pp_time 不大于 pb_time、不大于 pp_time − pb_time 或不大于 0 时这一 B-VOP 跳过不解。
 *   - DXVA 的 TRB[0] 取 pb_time、TRD[0] 取 pp_time（VA-API 的 mpeg4 宿主同此）。TRB[1]、TRD[1] 是隔行 B-VOP
 *     的场距离，本文件只认逐行 VOL（interlaced 为 1 的码流两项写 0，寄存器库只读第 0 对）。
 *   - 时间增量之后的标记位不是 1 时，按 ffmpeg 的做法从码流重新推出时间增量的位数并沿用到后面的 VOP
 *     （P-VOP 找 "标记 1、vop_coded 1、任意一位、intra_dc_vlc_thr 000"，其余找 "标记 1、vop_coded 1、000"）。
 *     这时交给加速器的 vop_time_increment_resolution 换成位数与之相同的值（见 Vlm4DxvaResolution）。
 * 参考关系与表面号与 vdecprobe_mpeg2.h 相同：I、P 是锚帧，B 用较旧与较新的锚帧；N-VOP 不起作业、不出帧，
 * 也不推锚帧，它分到一个表面号与"前向参考 = 较新的锚帧"，经 D3D 接口交给前端时由前端把前向参考拷过去；
 * 解过的锚帧不到两个时 B-VOP 跳过（ffmpeg 同此）。
 *
 * 本文件只认矩形、8 位、无 sprite、无可伸缩、不带复杂度估计头的 VOL：其余写原因拒绝（寄存器库与硬件对
 * sprite、数据分割与 RVLC 本来就拒绝，见寄存器库的入口说明）。走读停下的原因另记进 VLM4_WALK 的 Reject
 * （VLM4_REJ_*）与两个取值，Vlm4RejectText 按它们写一行「字段=取值」：文件一侧的建段按这两个把段结论归
 * unsupported、parser 或 error（vdecprobe_conflegacy.h 的 VclM4Build），内置向量那一侧不看它们。VLM4_VOP
 * 另记 vop_coded 的位号（CodedBit），单测按这一位构造 N-VOP。由 vdecprobe.c（经
 * vdecprobe_mpegdec.h）与 vdecprobe_test_legacy.c 包含。
 */
#ifndef VDECPROBE_MPEG4_H
#define VDECPROBE_MPEG4_H

#include "vdecprobe_mpeg2.h"     /* 读位、起始码、Z 字形表、表面号池与输出比对 */

/* MPEG-4 的缺省帧内、帧间矩阵（光栅次序，ISO/IEC 14496-2 第 6.3.3 节；与 ffmpeg 的 ff_mpeg4_default_intra_matrix、
   ff_mpeg4_default_non_intra_matrix 相同）。 */
static const uint8_t k_vlm4DefaultIntra[64] = {
   8, 17, 18, 19, 21, 23, 25, 27,
  17, 18, 19, 21, 23, 25, 27, 28,
  20, 21, 22, 23, 24, 26, 28, 30,
  21, 22, 23, 24, 26, 28, 30, 32,
  22, 23, 24, 26, 28, 30, 32, 35,
  23, 24, 26, 28, 30, 32, 35, 38,
  25, 26, 28, 30, 32, 35, 38, 41,
  27, 28, 30, 32, 35, 38, 41, 45,
};
static const uint8_t k_vlm4DefaultInter[64] = {
  16, 17, 18, 19, 20, 21, 22, 23,
  17, 18, 19, 20, 21, 22, 23, 24,
  18, 19, 20, 21, 22, 23, 24, 25,
  19, 20, 21, 22, 23, 24, 26, 27,
  20, 21, 22, 23, 25, 26, 27, 28,
  21, 22, 23, 24, 26, 27, 28, 30,
  22, 23, 24, 26, 27, 28, 30, 31,
  23, 24, 25, 27, 28, 30, 31, 33,
};

/* VOL 里本文件要的字段。 */
typedef struct {
  uint32_t VoType;
  uint32_t Verid;
  uint32_t Res;                  /* vop_time_increment_resolution */
  uint32_t Tib;                  /* 时间增量的位数：按 Res 算，VOP 头不符时按码流改（见文件头） */
  uint32_t Width;
  uint32_t Height;
  uint32_t Interlaced;
  uint32_t QuantType;
  uint32_t QuarterSample;
  uint32_t ResyncDisable;
  uint32_t DataPartitioned;
  uint32_t Rvlc;
  uint32_t Rrv;                  /* reduced_resolution_vop_enable */
  uint8_t  Q[2][64];             /* quant_type = 1 时的帧内、帧间矩阵（Z 字形次序） */
} VLM4_VOL;

/* 走读停下的原因。内置向量那一侧不看它（仍按 Vlm4Next 的返回值与 Why 报）；文件一侧的建段
   按它把段结论归 unsupported、parser 或 error，见 vdecprobe_conflegacy.h 的 VclM4Build。 */
#define VLM4_REJ_NONE        0u
#define VLM4_REJ_SHAPE       1u   /* video_object_layer_shape 不是矩形 */
#define VLM4_REJ_RES_ZERO    2u   /* vop_time_increment_resolution 为 0 */
#define VLM4_REJ_SPRITE      3u   /* sprite_enable 非 0（GMC 与静态 sprite） */
#define VLM4_REJ_NOT_8_BIT   4u
#define VLM4_REJ_COMPLEXITY  5u   /* 带复杂度估计头 */
#define VLM4_REJ_NEWPRED     6u
#define VLM4_REJ_SCALABILITY 7u
#define VLM4_REJ_SIZE_ZERO   8u   /* VOL 的宽或高为 0 */
#define VLM4_REJ_VOL_TRUNC   9u
#define VLM4_REJ_SVOP        10u  /* S-VOP */
#define VLM4_REJ_VOP_NO_VOL  11u  /* VOP 在任何 VOL 之前 */
#define VLM4_REJ_VOP_TRUNC   12u  /* VOP 头跑出这一段的末尾 */

typedef struct {
  const uint8_t *Es;
  uint32_t       Bytes;
  uint32_t       Pos;
  uint32_t       HaveVol;
  uint32_t       Pli;            /* VOS 的 profile_and_level_indication */
  VLM4_VOL       Vol;
  uint32_t       VolOffset;      /* 最近一个 VOL 的起始码偏移（原因行写位置用） */
  uint32_t       Reject;         /* 走读停下时的 VLM4_REJ_*（Vlm4Next 回 -1 时有效） */
  uint32_t       RejectValue;    /* 拒绝的那个字段的取值（形状、sprite_enable、宽度） */
  uint32_t       RejectValue2;   /* 第二个取值（高）；其余原因码为 0 */
  int64_t        TimeBase;
  int64_t        LastTimeBase;
  int64_t        LastNonB;
  int64_t        PpTime;
  uint32_t       A0;
  uint32_t       A1;
  uint32_t       Anchors;
  uint32_t       VopIndex;
  uint32_t       OutCount;
  uint32_t       LastAnchorOut;  /* 最近一个锚帧的输出帧号（N-VOP 的内容等于它） */
  uint32_t       Feedback;       /* StatusReportFeedbackNumber：每个 VOP 加一，从 1 起 */
} VLM4_WALK;

/* 一个 VOP。码流缓冲放 Es[VopOffset .. VopOffset + VopBytes)。 */
typedef struct {
  DXVA_PicParams_MPEG4_PART2 Pp;
  DXVA_QmatrixData           Qm;
  uint32_t                   HaveQm;      /* 1 = 交量化矩阵：每个 VOP 都交（规范 4.2 节），quant_type 为 0 时两张全 16 */
  DXVA_SliceInfo             Slice;
  uint32_t                   VopOffset;
  uint32_t                   VopBytes;
  uint32_t                   Index;
  char                       Type;        /* 'I'、'P'、'B'、'S' */
  uint32_t                   Coded;       /* vop_coded */
  uint32_t                   Skip;        /* 1 = 不起作业（N-VOP 或跳过的 B） */
  uint32_t                   Done;        /* 1 = 解出一帧 */
  uint32_t                   OutIndex;    /* Done 时的输出帧号，否则 VLM_NOREF */
  uint32_t                   SameAs;      /* N-VOP：内容等于这个输出帧号；其余 VLM_NOREF */
  uint32_t                   Surface;     /* 当前表面号；跳过的 B 为 VLM_NOREF */
  uint32_t                   Trb;
  uint32_t                   Trd;
  uint32_t                   MbBit;       /* 宏块数据起点（位，自 VOP 起始码第一个字节起） */
  uint32_t                   CodedBit;    /* vop_coded 那一位的位号（同上起算）；单测改这一位用 */
} VLM4_VOP;

static inline void
Vlm4WalkInit (VLM4_WALK *W, const uint8_t *Es, uint32_t Bytes)
{
  memset (W, 0, sizeof (*W));
  W->Es = Es;
  W->Bytes = Bytes;
  W->A0 = VLM_NOREF;
  W->A1 = VLM_NOREF;
  W->LastAnchorOut = VLM_NOREF;
}

/* vop_time_increment 的位数：按 ffmpeg 的 av_log2(res − 1) + 1，res 为 1 时也取 1 位。 */
static inline uint32_t
Vlm4TimeBits (uint32_t Res)
{
  uint32_t V = (Res > 1u) ? (Res - 1u) : 0u;
  uint32_t N = 0u;

  while (V != 0u) {
    N++;
    V >>= 1;
  }
  return (N == 0u) ? 1u : N;
}

/* 交给加速器的 vop_time_increment_resolution。加速器只能从这一项推时间增量的位数（ceil(log2(res))），用它越过
   VOP 头与带 header_extension_code 的视频包头里的 vop_time_increment（ffmpeg mpeg4videodec.c 的 decode_vop_header
   与视频包头一段用同一个 time_increment_bits）。VOL 的值与 VOP 头实际的位数相符时原样交；不相符的码流（VOP 头
   按文件头的做法改过位数）交位数恰为 Tib 的最小值 2^(Tib−1) + 1，加速器才按同一位数解头。TRB、TRD 仍按 VOL 的
   分辨率算，不受这一项影响。 */
static inline uint32_t
Vlm4DxvaResolution (const VLM4_VOL *V)
{
  if (Vlm4TimeBits (V->Res) == V->Tib) {
    return V->Res;
  }
  return (1u << (V->Tib - 1u)) + 1u;
}

/* 记下走读停下的原因（文件一侧的建段用）。Value、Value2 是这个原因里的两个字段取值。 */
static inline void
Vlm4Reject (VLM4_WALK *W, uint32_t Code, uint32_t Value, uint32_t Value2)
{
  W->Reject = Code;
  W->RejectValue = Value;
  W->RejectValue2 = Value2;
}

/* VOL 头（6.2.3）。只认本文件文件头列出的子集，其余写原因回 0。 */
static inline int
Vlm4Vol (VLM4_WALK *W, uint32_t At, char *Why, size_t Cap)
{
  VLM4_VOL *V = &W->Vol;
  VLM_BITS  B;
  uint32_t  Shape;
  uint32_t  Sprite;
  unsigned  K;

  memset (V, 0, sizeof (*V));
  W->VolOffset = At;
  VlmBitsAt (&B, W->Es, W->Bytes, At + 4u);
  (void)VlmBits (&B, 1u);                    /* random_accessible_vol */
  V->VoType = VlmBits (&B, 8u);
  if (VlmBits (&B, 1u) != 0u) {              /* is_object_layer_identifier */
    V->Verid = VlmBits (&B, 4u);
    (void)VlmBits (&B, 3u);                  /* video_object_layer_priority */
  } else {
    V->Verid = 1u;
  }
  if (VlmBits (&B, 4u) == 15u) {             /* aspect_ratio_info = extended_PAR */
    (void)VlmBits (&B, 16u);
  }
  if (VlmBits (&B, 1u) != 0u) {              /* vol_control_parameters */
    (void)VlmBits (&B, 2u);                  /* chroma_format */
    (void)VlmBits (&B, 1u);                  /* low_delay */
    if (VlmBits (&B, 1u) != 0u) {            /* vbv_parameters */
      static const unsigned k_vbv[11] = { 15u, 1u, 15u, 1u, 15u, 1u, 3u, 11u, 1u, 15u, 1u };

      for (K = 0u; K < 11u; K++) {
        (void)VlmBits (&B, k_vbv[K]);
      }
    }
  }
  Shape = VlmBits (&B, 2u);
  if (Shape != 0u) {
    Vlm4Reject (W, VLM4_REJ_SHAPE, Shape, 0u);
    snprintf (Why, Cap, "the VOL at byte %u has video_object_layer_shape %u (only rectangular is parsed)", (unsigned)At,
              (unsigned)Shape);
    return 0;
  }
  (void)VlmBits (&B, 1u);                    /* marker_bit */
  V->Res = VlmBits (&B, 16u);
  (void)VlmBits (&B, 1u);                    /* marker_bit */
  if (V->Res == 0u) {
    Vlm4Reject (W, VLM4_REJ_RES_ZERO, V->Res, 0u);
    snprintf (Why, Cap, "the VOL at byte %u has vop_time_increment_resolution 0", (unsigned)At);
    return 0;
  }
  V->Tib = Vlm4TimeBits (V->Res);
  if (VlmBits (&B, 1u) != 0u) {              /* fixed_vop_rate */
    (void)VlmBits (&B, V->Tib);              /* fixed_vop_time_increment */
  }
  (void)VlmBits (&B, 1u);
  V->Width = VlmBits (&B, 13u);
  (void)VlmBits (&B, 1u);
  V->Height = VlmBits (&B, 13u);
  (void)VlmBits (&B, 1u);
  V->Interlaced = VlmBits (&B, 1u);
  (void)VlmBits (&B, 1u);                    /* obmc_disable */
  Sprite = VlmBits (&B, (V->Verid == 1u) ? 1u : 2u);
  if (Sprite != 0u) {
    Vlm4Reject (W, VLM4_REJ_SPRITE, Sprite, 0u);
    snprintf (Why, Cap, "the VOL at byte %u has sprite_enable %u (sprites are not parsed)", (unsigned)At,
              (unsigned)Sprite);
    return 0;
  }
  if (VlmBits (&B, 1u) != 0u) {              /* not_8_bit */
    Vlm4Reject (W, VLM4_REJ_NOT_8_BIT, 1u, 0u);
    snprintf (Why, Cap, "the VOL at byte %u has not_8_bit 1 (only 8-bit with quant_precision 5 is parsed)",
              (unsigned)At);
    return 0;
  }
  V->QuantType = VlmBits (&B, 1u);
  if (V->QuantType != 0u) {
    /* 照 ffmpeg：先放缺省矩阵；载入的矩阵按 Z 字形次序读，遇 0 停，余下的项都取最后一个值 */
    for (K = 0u; K < 64u; K++) {
      V->Q[0][K] = k_vlm4DefaultIntra[k_vlmZigzag[K]];
      V->Q[1][K] = k_vlm4DefaultInter[k_vlmZigzag[K]];
    }
    for (Shape = 0u; Shape < 2u; Shape++) {
      if (VlmBits (&B, 1u) != 0u) {
        uint8_t Last = 0u;

        for (K = 0u; K < 64u; K++) {
          uint32_t Val = VlmBits (&B, 8u);

          if (Val == 0u) {
            break;
          }
          Last = (uint8_t)Val;
          V->Q[Shape][K] = Last;
        }
        for (; K < 64u; K++) {
          V->Q[Shape][K] = Last;
        }
      }
    }
  }
  V->QuarterSample = (V->Verid != 1u) ? VlmBits (&B, 1u) : 0u;
  if (VlmBits (&B, 1u) == 0u) {              /* complexity_estimation_disable */
    Vlm4Reject (W, VLM4_REJ_COMPLEXITY, 0u, 0u);
    snprintf (Why, Cap, "the VOL at byte %u carries a complexity estimation header (not parsed)", (unsigned)At);
    return 0;
  }
  V->ResyncDisable = VlmBits (&B, 1u);
  V->DataPartitioned = VlmBits (&B, 1u);
  if (V->DataPartitioned != 0u) {
    V->Rvlc = VlmBits (&B, 1u);
  }
  if (V->Verid != 1u) {
    if (VlmBits (&B, 1u) != 0u) {            /* newpred_enable */
      Vlm4Reject (W, VLM4_REJ_NEWPRED, 1u, 0u);
      snprintf (Why, Cap, "the VOL at byte %u has newpred_enable 1 (not parsed)", (unsigned)At);
      return 0;
    }
    V->Rrv = VlmBits (&B, 1u);
  }
  if (VlmBits (&B, 1u) != 0u) {              /* scalability */
    Vlm4Reject (W, VLM4_REJ_SCALABILITY, 1u, 0u);
    snprintf (Why, Cap, "the VOL at byte %u has scalability 1 (not parsed)", (unsigned)At);
    return 0;
  }
  if (VlmBitsOver (&B) != 0) {
    Vlm4Reject (W, VLM4_REJ_VOL_TRUNC, 0u, 0u);
    snprintf (Why, Cap, "the VOL at byte %u is truncated", (unsigned)At);
    return 0;
  }
  if ((V->Width == 0u) || (V->Height == 0u)) {
    Vlm4Reject (W, VLM4_REJ_SIZE_ZERO, V->Width, V->Height);
    snprintf (Why, Cap, "the VOL at byte %u has size %ux%u", (unsigned)At, (unsigned)V->Width, (unsigned)V->Height);
    return 0;
  }
  W->HaveVol = 1u;
  return 1;
}

/* VOP 头（6.2.5）到宏块数据之前，加上时间、跳过、参考与 DXVA 的填写。End 是这个 VOP 的末尾。 */
static inline int
Vlm4Vop (VLM4_WALK *W, uint32_t At, uint32_t End, VLM4_VOP *Vop, char *Why, size_t Cap)
{
  VLM4_VOL                   *V = &W->Vol;
  DXVA_PicParams_MPEG4_PART2 *Pp = &Vop->Pp;
  VLM_BITS                    B;
  uint32_t                    T;
  uint32_t                    Incr = 0u;
  uint32_t                    Ti;
  int64_t                     Time;
  int64_t                     PbTime = 0;
  uint32_t                    Rounding = 0u;
  uint32_t                    DcThr = 0u;
  uint32_t                    Tff = 0u;
  uint32_t                    Alt = 0u;
  uint32_t                    Quant = 0u;
  uint32_t                    Fcf = 1u;
  uint32_t                    Fcb = 1u;
  uint32_t                    Skip = 0u;
  uint32_t                    Surface;
  uint32_t                    Fwd = VLM_NOREF;
  uint32_t                    Bwd = VLM_NOREF;
  uint32_t                    MbW;
  uint32_t                    MbH;

  memset (Vop, 0, sizeof (*Vop));
  VlmBitsAt (&B, W->Es, End, At + 4u);
  T = VlmBits (&B, 2u);
  while ((VlmBits (&B, 1u) != 0u) && (Incr < 64u)) {   /* modulo_time_base */
    Incr++;
  }
  (void)VlmBits (&B, 1u);                               /* marker_bit */
  if ((VlmPeek (&B, V->Tib + 1u) & 1u) == 0u) {
    uint32_t N;

    for (N = 1u; N < 16u; N++) {
      if (T == 1u) {
        if ((VlmPeek (&B, N + 6u) & 0x37u) == 0x30u) {
          break;
        }
      } else if ((VlmPeek (&B, N + 5u) & 0x1Fu) == 0x18u) {
        break;
      }
    }
    V->Tib = N;
  }
  Ti = VlmBits (&B, V->Tib);
  if (T != 2u) {
    W->LastTimeBase = W->TimeBase;
    W->TimeBase += Incr;
    Time = W->TimeBase * (int64_t)V->Res + Ti;
    W->PpTime = Time - W->LastNonB;
    W->LastNonB = Time;
  } else {
    Time = (W->LastTimeBase + Incr) * (int64_t)V->Res + Ti;
    PbTime = W->PpTime - (W->LastNonB - Time);
    if ((W->PpTime <= PbTime) || (W->PpTime <= W->PpTime - PbTime) || (W->PpTime <= 0)) {
      Skip = 1u;
    }
  }
  (void)VlmBits (&B, 1u);                               /* marker_bit */
  /* vop_coded 的位号：N-VOP 的单测按它改这一位（位号自 VOP 起始码第一个字节起） */
  Vop->CodedBit = (uint32_t)(B.Bit - (uint64_t)At * 8u);
  Vop->Coded = VlmBits (&B, 1u);
  if (Vop->Coded != 0u) {
    if (T == 1u) {
      Rounding = VlmBits (&B, 1u);
    }
    if ((V->Rrv != 0u) && (T <= 1u)) {
      (void)VlmBits (&B, 1u);                           /* vop_reduced_resolution */
    }
    DcThr = VlmBits (&B, 3u);
    if (V->Interlaced != 0u) {
      Tff = VlmBits (&B, 1u);
      Alt = VlmBits (&B, 1u);
    }
    Quant = VlmBits (&B, 5u);
    if (T != 0u) {
      Fcf = VlmBits (&B, 3u);
    }
    if (T == 2u) {
      Fcb = VlmBits (&B, 3u);
    }
    if (VlmBitsOver (&B) != 0) {
      Vlm4Reject (W, VLM4_REJ_VOP_TRUNC, At, W->VopIndex);
      snprintf (Why, Cap, "VOP %u at byte %u: the header runs past the end of the VOP", (unsigned)W->VopIndex,
                (unsigned)At);
      return 0;
    }
    Vop->MbBit = (uint32_t)(B.Bit - (uint64_t)At * 8u);
  } else {
    Skip = 1u;
  }
  if (T == 3u) {
    Vlm4Reject (W, VLM4_REJ_SVOP, At, T);
    snprintf (Why, Cap, "VOP %u at byte %u is an S-VOP (sprites are not parsed)", (unsigned)W->VopIndex, (unsigned)At);
    return 0;
  }
  if ((T == 2u) && (Vop->Coded != 0u) && (W->Anchors < 2u)) {
    Skip = 1u;
  }

  /* 参考与表面号 */
  if (Vop->Coded == 0u) {
    Surface = VlmPickSurface (W->A0, W->A1);
    Fwd = W->A1;
    Vop->SameAs = W->LastAnchorOut;
  } else if (Skip != 0u) {
    Surface = VLM_NOREF;
    Vop->SameAs = VLM_NOREF;
  } else if (T != 2u) {
    uint32_t Prev = W->A1;

    Surface = VlmPickSurface (W->A0, W->A1);
    W->A0 = W->A1;
    W->A1 = Surface;
    W->Anchors++;
    Fwd = (T == 0u) ? VLM_NOREF : ((Prev != VLM_NOREF) ? Prev : Surface);
    Vop->SameAs = VLM_NOREF;
  } else {
    Surface = VlmPickSurface (W->A0, W->A1);
    Fwd = W->A0;
    Bwd = W->A1;
    Vop->SameAs = VLM_NOREF;
  }

  Vop->VopOffset = At;
  Vop->VopBytes = End - At;
  Vop->Index = W->VopIndex;
  Vop->Type = "IPBS"[T];
  Vop->Skip = Skip;
  Vop->Done = (Skip == 0u) ? 1u : 0u;
  Vop->OutIndex = (Vop->Done != 0u) ? W->OutCount : VLM_NOREF;
  Vop->Surface = Surface;
  if (Vop->Done != 0u) {
    if (T != 2u) {
      W->LastAnchorOut = W->OutCount;
    }
    W->OutCount++;
  }
  if ((T == 2u) && (Skip == 0u)) {
    Vop->Trb = (uint32_t)PbTime;
    Vop->Trd = (uint32_t)W->PpTime;
  }
  W->VopIndex++;
  W->Feedback++;

  /* DXVA_PicParams_MPEG4_PART2：字段次序与取法照 VA-API 的 mpeg4 宿主，语义照 DXVA 的 MPEG-4 Part 2 规范 */
  MbW = (V->Width + 15u) / 16u;
  MbH = (V->Height + 15u) / 16u;
  Pp->short_video_header = 0u;
  Pp->vop_coding_type = (UCHAR)T;
  Pp->vop_quant = (UCHAR)Quant;
  Pp->wDecodedPictureIndex = (WORD)Surface;
  Pp->wDeblockedPictureIndex = (WORD)Surface;
  Pp->wForwardRefPictureIndex = (WORD)Fwd;
  Pp->wBackwardRefPictureIndex = (WORD)Bwd;
  Pp->vop_time_increment_resolution = (USHORT)Vlm4DxvaResolution (V);
  Pp->TRB[0] = Vop->Trb;
  Pp->TRD[0] = Vop->Trd;
  Pp->TRB[1] = 0u;
  Pp->TRD[1] = 0u;
  Pp->unPicPostProc = 0u;
  Pp->interlaced = (USHORT)V->Interlaced;
  Pp->quant_type = (USHORT)V->QuantType;
  Pp->quarter_sample = (USHORT)V->QuarterSample;
  Pp->resync_marker_disable = (USHORT)V->ResyncDisable;
  Pp->data_partitioned = (USHORT)V->DataPartitioned;
  Pp->reversible_vlc = (USHORT)V->Rvlc;
  Pp->reduced_resolution_vop_enable = (USHORT)V->Rrv;
  Pp->vop_coded = (USHORT)Vop->Coded;
  Pp->vop_rounding_type = (USHORT)Rounding;
  Pp->intra_dc_vlc_thr = (USHORT)DcThr;
  Pp->top_field_first = (USHORT)Tff;
  Pp->alternate_vertical_scan_flag = (USHORT)Alt;
  Pp->profile_and_level_indication = (UCHAR)W->Pli;
  Pp->video_object_layer_verid = (UCHAR)V->Verid;
  Pp->vop_width = (WORD)V->Width;
  Pp->vop_height = (WORD)V->Height;
  Pp->wSpriteBitFields = 0u;
  Pp->vop_fcode_forward = (UCHAR)Fcf;
  Pp->vop_fcode_backward = (UCHAR)Fcb;
  Pp->StatusReportFeedbackNumber = (USHORT)W->Feedback;

  /* 量化矩阵每个 VOP 都交（规范 4.2 节："shall be sent explicitly by the host software decoder for every picture"）：
     bNewQmatrix[0]、[1] 为 1，[2]、[3] 为 0；quant_type 为 0 时两张表全写 16，为 1 时写 VOL 的两张（Z 字形次序）。 */
  {
    unsigned K;

    Vop->HaveQm = 1u;
    Vop->Qm.bNewQmatrix[0] = 1u;
    Vop->Qm.bNewQmatrix[1] = 1u;
    Vop->Qm.bNewQmatrix[2] = 0u;
    Vop->Qm.bNewQmatrix[3] = 0u;
    for (K = 0u; K < 64u; K++) {
      Vop->Qm.Qmatrix[0][K] = (V->QuantType != 0u) ? V->Q[0][K] : 16u;
      Vop->Qm.Qmatrix[1][K] = (V->QuantType != 0u) ? V->Q[1][K] : 16u;
    }
  }

  Vop->Slice.wHorizontalPosition = 0u;
  Vop->Slice.wVerticalPosition = 0u;
  Vop->Slice.dwSliceBitsInBuffer = Vop->VopBytes * 8u;
  Vop->Slice.dwSliceDataLocation = 0u;
  Vop->Slice.bStartCodeBitOffset = 0u;
  Vop->Slice.wMBbitOffset = (WORD)Vop->MbBit;
  Vop->Slice.wNumberMBsInSlice = (WORD)(MbW * MbH);
  Vop->Slice.wQuantizerScaleCode = (WORD)Quant;
  Vop->Slice.wBadSliceChopping = 0u;
  return 1;
}

/*
 * 走读停下的原因行（文件一侧的建段写它）：字段=取值，与 Vlm4Next 写进 Why 的那一行措辞不同——
 * 那一行是给内置向量看的，不带「字段=取值」的形状。W 的 Reject 为 VLM4_REJ_NONE 时回 0（没有原因可写）。
 * 位置取拒绝处的偏移：VOL 的起始码（VolOffset）与 VOP 的起始码（RejectValue）。
 */
static inline int
Vlm4RejectText (const VLM4_WALK *W, char *Why, size_t Cap)
{
  switch (W->Reject) {
  case VLM4_REJ_SHAPE:
    snprintf (Why, Cap, "the VOL at byte %u: video_object_layer_shape=%u (only rectangular is parsed)",
              (unsigned)W->VolOffset, (unsigned)W->RejectValue);
    return 1;
  case VLM4_REJ_RES_ZERO:
    snprintf (Why, Cap, "the VOL at byte %u: vop_time_increment_resolution=%u", (unsigned)W->VolOffset,
              (unsigned)W->RejectValue);
    return 1;
  case VLM4_REJ_SPRITE:
    snprintf (Why, Cap, "the VOL at byte %u: sprite_enable=%u (the hardware has no sprite mode)",
              (unsigned)W->VolOffset, (unsigned)W->RejectValue);
    return 1;
  case VLM4_REJ_NOT_8_BIT:
    snprintf (Why, Cap, "the VOL at byte %u: not_8_bit=%u (only 8-bit is parsed)", (unsigned)W->VolOffset,
              (unsigned)W->RejectValue);
    return 1;
  case VLM4_REJ_COMPLEXITY:
    snprintf (Why, Cap, "the VOL at byte %u: complexity_estimation_disable=0 (the header is not parsed)",
              (unsigned)W->VolOffset);
    return 1;
  case VLM4_REJ_NEWPRED:
    snprintf (Why, Cap, "the VOL at byte %u: newpred_enable=%u", (unsigned)W->VolOffset, (unsigned)W->RejectValue);
    return 1;
  case VLM4_REJ_SCALABILITY:
    snprintf (Why, Cap, "the VOL at byte %u: scalability=%u", (unsigned)W->VolOffset, (unsigned)W->RejectValue);
    return 1;
  case VLM4_REJ_SIZE_ZERO:
    snprintf (Why, Cap, "the VOL at byte %u: video_object_layer_width=%u video_object_layer_height=%u",
              (unsigned)W->VolOffset, (unsigned)W->RejectValue, (unsigned)W->RejectValue2);
    return 1;
  case VLM4_REJ_VOL_TRUNC:
    snprintf (Why, Cap, "the VOL at byte %u is truncated", (unsigned)W->VolOffset);
    return 1;
  case VLM4_REJ_SVOP:
    snprintf (Why, Cap, "the VOP at byte %u: vop_coding_type=%u (an S-VOP: the hardware has no sprite mode)",
              (unsigned)W->RejectValue, (unsigned)W->RejectValue2);
    return 1;
  case VLM4_REJ_VOP_NO_VOL:
    snprintf (Why, Cap, "the VOP at byte %u comes before any VOL", (unsigned)W->RejectValue);
    return 1;
  case VLM4_REJ_VOP_TRUNC:
    snprintf (Why, Cap, "VOP %u at byte %u: the header runs past the end of the VOP",
              (unsigned)W->RejectValue2, (unsigned)W->RejectValue);
    return 1;
  default:
    return 0;
  }
}

/* 取下一个 VOP。回 1 = *Vop 是下一个；0 = 码流完了；-1 = 不合本文件的语法，Why 写位置与字段。 */
static inline int
Vlm4Next (VLM4_WALK *W, VLM4_VOP *Vop, char *Why, size_t Cap)
{
  uint32_t At;

  Why[0] = '\0';
  for (;;) {
    uint32_t Code;

    if (VlmNextStart (W->Es, W->Bytes, W->Pos, &At) == 0) {
      W->Pos = W->Bytes;
      return 0;
    }
    Code = W->Es[At + 3u];
    W->Pos = At + 4u;
    if (Code == 0xB0u) {                       /* visual_object_sequence */
      W->Pli = (At + 4u < W->Bytes) ? W->Es[At + 4u] : 0u;
    } else if ((Code >= 0x20u) && (Code <= 0x2Fu)) {
      if (Vlm4Vol (W, At, Why, Cap) == 0) {
        return -1;
      }
    } else if (Code == 0xB3u) {                /* group_of_vop：time_code 重置 time_base（ffmpeg 同此） */
      VLM_BITS B;
      uint32_t H;
      uint32_t M;
      uint32_t S;

      VlmBitsAt (&B, W->Es, W->Bytes, At + 4u);
      if (VlmPeek (&B, 23u) != 0u) {
        H = VlmBits (&B, 5u);
        M = VlmBits (&B, 6u);
        (void)VlmBits (&B, 1u);
        S = VlmBits (&B, 6u);
        W->TimeBase = (int64_t)S + 60 * ((int64_t)M + 60 * (int64_t)H);
      }
    } else if (Code == 0xB6u) {
      uint32_t End;

      if (W->HaveVol == 0u) {
        Vlm4Reject (W, VLM4_REJ_VOP_NO_VOL, At, 0u);
        snprintf (Why, Cap, "the VOP at byte %u comes before any VOL", (unsigned)At);
        return -1;
      }
      if (VlmNextStart (W->Es, W->Bytes, At + 4u, &End) == 0) {
        End = W->Bytes;
      }
      W->Pos = End;
      return Vlm4Vop (W, At, End, Vop, Why, Cap) ? 1 : -1;
    }
    /* 其余起始码（visual_object、video_object、用户数据）不影响 VOP */
  }
}

#endif /* VDECPROBE_MPEG4_H */
