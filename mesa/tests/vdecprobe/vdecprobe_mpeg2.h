/*
 * vdecprobe_mpeg2.h：MPEG-1/2 的主机侧解析（造 DXVA 1.0 的三个结构）与 MPEG-1/2、MPEG-4 Part 2 各组共用的输出比对（纯逻辑）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * DXVA 规定图像层以上的语法由宿主解析：宿主读序列头、序列扩展、GOP 头、图像头、图像编码扩展与量化矩阵
 * 扩展，填 DXVA_PictureParameters、DXVA_QmatrixData 与 DXVA_SliceInfo，把这幅图像的片（每片带起始码）
 * 连续放进码流缓冲；硬件从第一片的起始码起自己解片头与宏块。本文件就是探针一侧的这份宿主：逐幅遍历一段
 * 基本流，给出每幅图像的三个结构、码流区间与参考关系，不访问设备、不调寄存器库。三个结构的填法照
 * ffmpeg 的 DXVA2 宿主（ext-src\ffmpeg-libavcodec\libavcodec\dxva2_mpeg2.c 的
 * ff_dxva2_mpeg2_fill_picture_parameters、ff_dxva2_mpeg2_fill_quantization_matrices、ff_dxva2_mpeg2_fill_slice），
 * 只取字段的事实；语法照 ISO/IEC 13818-2（ext-src\itu-h262\T-REC-H.262-200002-S!!PDF-E.pdf）第 6.2 节。
 *
 * 片的 wHorizontalPosition 与 wNumberMBsInSlice 照 ffmpeg：解出片里第一个宏块的 macroblock_address_increment
 * （ISO/IEC 13818-2 表 B-1，含 escape 加 33 与 MPEG-1 的 stuffing）得第一个宏块的列，个数是相邻两片第一个宏块序号
 * 之差。本项目的寄存器库与硬件不读这两项（硬件自己解片头），别的显卡的 DXVA 解码器读。
 *
 * MPEG-1：ffmpeg 不为 MPEG-1 走 DXVA，本文件按 DXVA 的约定填：wBitstreamPCEelements 写 0（规范原文 "It is not used
 * and must be zero ... for non-MPEG-2 video"；MPEG2and1_VLD 的解码器据此认出 MPEG-1），f_code 照 MPEG-2 的四个
 * 半字节复制（前向两格是 forward_f_code，后向两格是 backward_f_code，不用的写 0xF），full_pel_forward_vector
 * 为 1 时 bMVprecisionAndChromaRelation 写 2（规范：2 = 整像素）。依据 ext-src\ms-learn-dxva-legacy\
 * ns-dxva-_dxva_pictureparameters.md 的 wBitstreamFcodes、wBitstreamPCEelements 两节。
 *
 * 参考关系与表面号照 ffmpeg mpeg12dec 的做法：I、P 是锚帧，每个新的锚帧把上一个锚帧推成"较旧的锚帧"；P 的前向
 * 参考是较新的锚帧，B 的前向、后向是较旧与较新的锚帧；场对的两场写同一块表面，P 第二场的前向仍是本帧之前
 * 的锚帧（同一帧的另一场由寄存器库按 bSecondField 自己取当前帧）。不封闭的 GOP 开头没有前向参考的 B
 * （解过的锚帧不到两个）不解，与 ffmpeg 跳过的帧相同。表面号取池里（VLM_SURFACES 个）第一个不是两个锚帧
 * 的号；每帧解完立即读回，非参考帧的表面可以在下一帧重用。
 *
 * 输出比对（MPEG-1/2 与 MPEG-4 共用，见本文件末段）：每帧对生成文件里的期望值算 CRC32 与块样本和。
 * MPEG-1/2 与 MPEG-4 Part 2 的反变换不逐位规定（ISO/IEC 13818-2 附录 A 只规定精度），本硬件与参照解码器的
 * 输出可以在个别样本的最低位上不同。判据因此是"每个 16x16 亮度块与 8x8 色度块的样本和与参照之差不超过
 * 块内样本数的 2 倍"：它是一致性测试工具 fluster 对这两种格式所用的逐样本容差 2（PixelComparisonTest，
 * compare_yuv_files 的 tolerance = 2）的必要条件，参照帧本身不用随探针带上。CRC32 与参照相同时另记"逐位相同"。
 * 一张帧超差时另做一次底色审计（VlmFillAudit）：整行还是提交前的填充值时记作"这一行没被写过"，按平面与行奇偶
 * 分开数——场图的第二场只写自己那些行，写错时留下的正是底色行，这一行读数把它与"写对了位置但值错"分开。
 *
 * 由 vdecprobe.c（经 vdecprobe_mpegdec.h）与 vdecprobe_test_legacy.c 包含；只依赖 C 标准头、<windows.h> 与 <dxva.h>。
 */
#ifndef VDECPROBE_MPEG2_H
#define VDECPROBE_MPEG2_H

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <windows.h>
#include <dxva.h>

#define VLM_SURFACES       4u        /* 每段的表面号池：两个锚帧加当前帧还余一个 */
#define VLM_NOREF          0xFFFFu   /* DXVA 的"没有这个参考"，也是"不完成一帧"的输出帧号 */
/* 一幅图像的片数上限。前端给 MPEG-1/2 的片控制缓冲是 1088/16 的 8 倍、544 项，内置向量各段都在这个数之内；
   文件一侧的一致性码流里有每行切片之外更细的切法（720x480 的一段每幅 1350 片），因此上限取 1920x1088 的
   全部宏块各一片（120 x 68 = 8160）向上取整，两种入口共用一张表。 */
#define VLM2_SLICES_MAX    8192u

/* ---- 码流读位 ----------------------------------------------------------------------------------------------- */

typedef struct {
  const uint8_t *P;
  uint32_t       Bytes;
  uint64_t       Bit;      /* 下一位在 P 里的位号 */
} VLM_BITS;

static inline void
VlmBitsAt (VLM_BITS *B, const uint8_t *P, uint32_t Bytes, uint32_t Byte)
{
  B->P = P;
  B->Bytes = Bytes;
  B->Bit = (uint64_t)Byte * 8u;
}

/* 读 N 位（N 不大于 32），高位在前；越过缓冲末尾的位按 0 读（调用方另判是否越界）。 */
static inline uint32_t
VlmBits (VLM_BITS *B, unsigned N)
{
  uint32_t V = 0u;
  unsigned I;

  for (I = 0u; I < N; I++) {
    uint64_t Byte = B->Bit >> 3;
    uint32_t Bit = 0u;

    if (Byte < (uint64_t)B->Bytes) {
      Bit = ((uint32_t)B->P[Byte] >> (7u - (unsigned)(B->Bit & 7u))) & 1u;
    }
    V = (V << 1) | Bit;
    B->Bit++;
  }
  return V;
}

/* 看 N 位而不前进。 */
static inline uint32_t
VlmPeek (VLM_BITS *B, unsigned N)
{
  uint64_t Save = B->Bit;
  uint32_t V = VlmBits (B, N);

  B->Bit = Save;
  return V;
}

/* 已读的位越过缓冲末尾时回 1。 */
static inline int
VlmBitsOver (const VLM_BITS *B)
{
  return (B->Bit > (uint64_t)B->Bytes * 8u) ? 1 : 0;
}

/* 从 From 起找下一个起始码前缀 00 00 01（其后至少还有一个字节）。找到回 1 并写 *At。 */
static inline int
VlmNextStart (const uint8_t *P, uint32_t Bytes, uint32_t From, uint32_t *At)
{
  uint32_t I;

  for (I = From; (I + 3u) < Bytes; I++) {
    if ((P[I] == 0u) && (P[I + 1u] == 0u) && (P[I + 2u] == 1u)) {
      *At = I;
      return 1;
    }
  }
  return 0;
}

/* Z 字形扫描次序：第 i 个系数在 8x8 光栅里的位置（ISO/IEC 13818-2 图 7-2；与寄存器库的
   vcodec_vdpu121_zigzag 同一张表）。MPEG-4 的量化矩阵同样按它载入。 */
static const uint8_t k_vlmZigzag[64] = {
   0,  1,  8, 16,  9,  2,  3, 10, 17, 24, 32, 25, 18, 11,  4,  5,
  12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13,  6,  7, 14, 21, 28,
  35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
  58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63,
};

/* MPEG-1/2 的缺省帧内矩阵（光栅次序，ISO/IEC 13818-2 第 6.3.11 节；与 ffmpeg 的
   ff_mpeg1_default_intra_matrix 相同）。缺省帧间矩阵全为 16。 */
static const uint8_t k_vlm2DefaultIntra[64] = {
   8, 16, 19, 22, 26, 27, 29, 34,
  16, 16, 22, 24, 27, 29, 34, 37,
  19, 22, 26, 27, 29, 34, 34, 38,
  22, 22, 26, 27, 29, 34, 37, 40,
  22, 26, 27, 29, 32, 35, 40, 48,
  26, 27, 29, 32, 35, 40, 48, 58,
  26, 27, 29, 34, 38, 46, 56, 69,
  27, 29, 35, 38, 46, 56, 69, 83,
};

/* macroblock_address_increment 的码表（ISO/IEC 13818-2 表 B-1；与 ffmpeg 的 ff_mpeg12_mbAddrIncrTable 相同）：
   第 i 项是增量 i + 1 的码字与位长，第 33 项是 macroblock_escape（加 33），第 34 项是 MPEG-1 的 macroblock_stuffing。 */
static const uint8_t k_vlm2MbIncr[35][2] = {
  { 0x1u, 1u },  { 0x3u, 3u },  { 0x2u, 3u },  { 0x3u, 4u },  { 0x2u, 4u },  { 0x3u, 5u },  { 0x2u, 5u },
  { 0x7u, 7u },  { 0x6u, 7u },  { 0xBu, 8u },  { 0xAu, 8u },  { 0x9u, 8u },  { 0x8u, 8u },  { 0x7u, 8u },
  { 0x6u, 8u },  { 0x17u, 10u }, { 0x16u, 10u }, { 0x15u, 10u }, { 0x14u, 10u }, { 0x13u, 10u }, { 0x12u, 10u },
  { 0x23u, 11u }, { 0x22u, 11u }, { 0x21u, 11u }, { 0x20u, 11u }, { 0x1Fu, 11u }, { 0x1Eu, 11u }, { 0x1Du, 11u },
  { 0x1Cu, 11u }, { 0x1Bu, 11u }, { 0x1Au, 11u }, { 0x19u, 11u }, { 0x18u, 11u }, { 0x8u, 11u },  { 0xFu, 11u },
};

/* 片里第一个宏块的列：照 ffmpeg mpeg_decode_slice，逐个读增量码，escape 加 33、stuffing 跳过，读到普通码时加上
   (增量 − 1) 停。码字不在表里时回 0 并写 *Bad。 */
static inline uint32_t
Vlm2FirstMbX (VLM_BITS *B, int *Bad)
{
  uint32_t X = 0u;
  unsigned Guard;

  *Bad = 0;
  for (Guard = 0u; Guard < 256u; Guard++) {
    unsigned I;
    int      Hit = -1;

    for (I = 0u; I < 35u; I++) {
      if (VlmPeek (B, k_vlm2MbIncr[I][1]) == (uint32_t)k_vlm2MbIncr[I][0]) {
        Hit = (int)I;
        break;
      }
    }
    if ((Hit < 0) || (VlmBitsOver (B) != 0)) {
      *Bad = 1;
      return 0u;
    }
    (void)VlmBits (B, k_vlm2MbIncr[Hit][1]);
    if (Hit == 33) {
      X += 33u;
    } else if (Hit < 33) {
      return X + (uint32_t)Hit;
    }
  }
  *Bad = 1;
  return 0u;
}

/* ---- MPEG-1/2 的逐幅遍历 ---------------------------------------------------------------------------------------- */

/* 遍历一段基本流的状态。Q 的四张表按码流的 Z 字形次序存（也就是 DXVA_QmatrixData 的次序）：帧内亮度、帧间
   亮度、帧内色度、帧间色度。 */
typedef struct {
  const uint8_t *Es;
  uint32_t       Bytes;
  uint32_t       Pos;           /* 下一个要处理的起始码从这里起找 */
  uint32_t       HaveSeq;       /* 1 = 读到过序列头 */
  uint32_t       Mpeg2;         /* 1 = 当前序列头之后有序列扩展 */
  uint32_t       Width;         /* 可见宽高（含序列扩展的高位） */
  uint32_t       Height;
  uint32_t       ProgSeq;       /* progressive_sequence；MPEG-1 恒为 1 */
  uint32_t       ChromaFormat;  /* chroma_format；MPEG-1 恒为 1（4:2:0） */
  uint8_t        Q[4][64];
  uint32_t       ClosedGop;     /* 最近一个 GOP 头的 closed_gop */
  uint32_t       A0;            /* 较旧的锚帧表面；VLM_NOREF = 没有 */
  uint32_t       A1;            /* 较新的锚帧表面 */
  uint32_t       Anchors;       /* 解过的锚帧数（跳 B 的判据只看是否不到 2） */
  uint32_t       PendStruct;    /* 等第二场的那一帧的第一场 picture_structure；0 = 没有 */
  uint32_t       PendSurface;
  uint32_t       PendSkip;
  uint32_t       PendPrev;      /* 那一帧之前的锚帧（P 第二场的前向参考） */
  uint32_t       PendFwd;
  uint32_t       PendBwd;
  uint32_t       PicIndex;      /* 下一幅图像的序号 */
  uint32_t       OutCount;      /* 已完成的输出帧数 */
} VLM2_WALK;

/* 一幅图像。Slices 的位置相对 StreamOffset（这幅图像第一片的起始码），StreamBytes 是第一片到最后一片
   末尾的字节数：码流缓冲按原样放这一段，第一片在偏移 0。 */
typedef struct {
  DXVA_PictureParameters Pp;
  DXVA_QmatrixData       Qm;
  DXVA_SliceInfo         Slices[VLM2_SLICES_MAX];
  uint32_t               SliceCount;
  uint32_t               StreamOffset;
  uint32_t               StreamBytes;
  uint32_t               Index;         /* 解码次序的图像序号 */
  char                   Type;          /* 'I'、'P'、'B' */
  uint32_t               Mpeg1;         /* 1 = MPEG-1 图像（没有序列扩展） */
  uint32_t               Structure;     /* picture_structure：1 顶场、2 底场、3 帧图 */
  uint32_t               SecondField;
  uint32_t               Skip;          /* 1 = 没有前向参考的 B，不解 */
  uint32_t               Done;          /* 1 = 这幅图像完成一帧（帧图或第二场，且没有跳过） */
  uint32_t               OutIndex;      /* Done 时的输出帧号，否则 VLM_NOREF */
  uint32_t               Surface;       /* 当前表面号；跳过时 VLM_NOREF */
  uint32_t               TemporalRef;
  uint32_t               MbWidth;       /* 帧的宏块宽高 */
  uint32_t               MbHeight;
} VLM2_PIC;

static inline void
Vlm2WalkInit (VLM2_WALK *W, const uint8_t *Es, uint32_t Bytes)
{
  memset (W, 0, sizeof (*W));
  W->Es = Es;
  W->Bytes = Bytes;
  W->ProgSeq = 1u;
  W->ChromaFormat = 1u;
  W->A0 = VLM_NOREF;
  W->A1 = VLM_NOREF;
}

/* 池里第一个不是两个锚帧的表面号。 */
static inline uint32_t
VlmPickSurface (uint32_t A0, uint32_t A1)
{
  uint32_t S;

  for (S = 0u; S < VLM_SURFACES; S++) {
    if ((S != A0) && (S != A1)) {
      return S;
    }
  }
  return VLM_NOREF;
}

/* 缺省矩阵装进四张表（Z 字形次序）：帧内两张取缺省帧内矩阵，帧间两张全 16。 */
static inline void
Vlm2DefaultMatrices (VLM2_WALK *W)
{
  unsigned I;

  for (I = 0u; I < 64u; I++) {
    W->Q[0][I] = k_vlm2DefaultIntra[k_vlmZigzag[I]];
    W->Q[1][I] = 16u;
    W->Q[2][I] = W->Q[0][I];
    W->Q[3][I] = 16u;
  }
}

/* 读 64 个 8 位值进一张表（码流就是 Z 字形次序）。 */
static inline void
Vlm2LoadMatrix (VLM_BITS *B, uint8_t *Dst)
{
  unsigned I;

  for (I = 0u; I < 64u; I++) {
    Dst[I] = (uint8_t)VlmBits (B, 8u);
  }
}

/* 序列头（6.2.2.1）：宽高与两张可载入的矩阵；没有载入的矩阵回到缺省值，色度随亮度（ffmpeg 同）。 */
static inline int
Vlm2SeqHeader (VLM2_WALK *W, uint32_t At, char *Why, size_t Cap)
{
  VLM_BITS B;

  VlmBitsAt (&B, W->Es, W->Bytes, At + 4u);
  W->Width = VlmBits (&B, 12u);
  W->Height = VlmBits (&B, 12u);
  (void)VlmBits (&B, 4u);         /* aspect_ratio_information */
  (void)VlmBits (&B, 4u);         /* frame_rate_code */
  (void)VlmBits (&B, 18u);        /* bit_rate_value */
  (void)VlmBits (&B, 1u);         /* marker_bit */
  (void)VlmBits (&B, 10u);        /* vbv_buffer_size_value */
  (void)VlmBits (&B, 1u);         /* constrained_parameters_flag */
  Vlm2DefaultMatrices (W);
  if (VlmBits (&B, 1u) != 0u) {   /* load_intra_quantiser_matrix */
    Vlm2LoadMatrix (&B, W->Q[0]);
    memcpy (W->Q[2], W->Q[0], 64u);
  }
  if (VlmBits (&B, 1u) != 0u) {   /* load_non_intra_quantiser_matrix */
    Vlm2LoadMatrix (&B, W->Q[1]);
    memcpy (W->Q[3], W->Q[1], 64u);
  }
  if (VlmBitsOver (&B) != 0) {
    snprintf (Why, Cap, "the sequence header at byte %u is truncated", (unsigned)At);
    return 0;
  }
  if ((W->Width == 0u) || (W->Height == 0u)) {
    snprintf (Why, Cap, "the sequence header at byte %u has size %ux%u", (unsigned)At, (unsigned)W->Width,
              (unsigned)W->Height);
    return 0;
  }
  W->HaveSeq = 1u;
  W->Mpeg2 = 0u;
  W->ProgSeq = 1u;
  W->ChromaFormat = 1u;
  return 1;
}

/* 图像头与图像编码扩展里本文件要的字段（一幅图像读到片之前逐步填）。 */
typedef struct {
  uint32_t Have;            /* 1 = 读到了图像头 */
  uint32_t At;              /* 图像起始码的偏移 */
  uint32_t TemporalRef;
  uint32_t Type;            /* picture_coding_type：1 I、2 P、3 B、4 D */
  uint32_t FullPelFwd;
  uint32_t FwdCode;
  uint32_t FullPelBwd;
  uint32_t BwdCode;
  uint32_t HaveExt;         /* 1 = 读到了图像编码扩展 */
  uint32_t FCode[2][2];
  uint32_t IntraDcPrecision;
  uint32_t Structure;
  uint32_t TopFieldFirst;
  uint32_t FramePredFrameDct;
  uint32_t ConcealmentMv;
  uint32_t QScaleType;
  uint32_t IntraVlcFormat;
  uint32_t AlternateScan;
  uint32_t RepeatFirstField;
  uint32_t Chroma420Type;
  uint32_t ProgressiveFrame;
} VLM2_HDR;

/* 扩展起始码（6.2.2.3、6.2.3.1、6.2.3.2）：序列扩展、量化矩阵扩展与图像编码扩展，其余忽略。 */
static inline int
Vlm2Extension (VLM2_WALK *W, VLM2_HDR *H, uint32_t At, char *Why, size_t Cap)
{
  VLM_BITS B;
  uint32_t Id;

  VlmBitsAt (&B, W->Es, W->Bytes, At + 4u);
  Id = VlmBits (&B, 4u);
  if (Id == 1u) {                 /* sequence_extension */
    (void)VlmBits (&B, 8u);       /* profile_and_level_indication */
    W->ProgSeq = VlmBits (&B, 1u);
    W->ChromaFormat = VlmBits (&B, 2u);
    W->Width |= VlmBits (&B, 2u) << 12;
    W->Height |= VlmBits (&B, 2u) << 12;
    W->Mpeg2 = 1u;
  } else if (Id == 3u) {          /* quant_matrix_extension：帧内与帧间各带色度一份，ffmpeg 同此 */
    if (VlmBits (&B, 1u) != 0u) {
      Vlm2LoadMatrix (&B, W->Q[0]);
      memcpy (W->Q[2], W->Q[0], 64u);
    }
    if (VlmBits (&B, 1u) != 0u) {
      Vlm2LoadMatrix (&B, W->Q[1]);
      memcpy (W->Q[3], W->Q[1], 64u);
    }
    if (VlmBits (&B, 1u) != 0u) {
      Vlm2LoadMatrix (&B, W->Q[2]);
    }
    if (VlmBits (&B, 1u) != 0u) {
      Vlm2LoadMatrix (&B, W->Q[3]);
    }
  } else if (Id == 8u) {          /* picture_coding_extension */
    if (H->Have == 0u) {
      snprintf (Why, Cap, "a picture coding extension at byte %u has no picture header before it", (unsigned)At);
      return 0;
    }
    H->FCode[0][0] = VlmBits (&B, 4u);
    H->FCode[0][1] = VlmBits (&B, 4u);
    H->FCode[1][0] = VlmBits (&B, 4u);
    H->FCode[1][1] = VlmBits (&B, 4u);
    H->IntraDcPrecision = VlmBits (&B, 2u);
    H->Structure = VlmBits (&B, 2u);
    H->TopFieldFirst = VlmBits (&B, 1u);
    H->FramePredFrameDct = VlmBits (&B, 1u);
    H->ConcealmentMv = VlmBits (&B, 1u);
    H->QScaleType = VlmBits (&B, 1u);
    H->IntraVlcFormat = VlmBits (&B, 1u);
    H->AlternateScan = VlmBits (&B, 1u);
    H->RepeatFirstField = VlmBits (&B, 1u);
    H->Chroma420Type = VlmBits (&B, 1u);
    H->ProgressiveFrame = VlmBits (&B, 1u);
    H->HaveExt = 1u;
    if (H->Structure == 0u) {
      snprintf (Why, Cap, "the picture coding extension at byte %u has picture_structure 0 (reserved)", (unsigned)At);
      return 0;
    }
  }
  if (VlmBitsOver (&B) != 0) {
    snprintf (Why, Cap, "the extension (id %u) at byte %u is truncated", (unsigned)Id, (unsigned)At);
    return 0;
  }
  return 1;
}

/* 一幅图像读完片之后：定参考与表面号，填三个结构。Starts 是各片起始码的偏移，End 是最后一片的末尾。 */
static inline int
Vlm2Finish (VLM2_WALK *W, const VLM2_HDR *H, const uint32_t *Starts, uint32_t Count, uint32_t End, VLM2_PIC *Pic,
            char *Why, size_t Cap)
{
  DXVA_PictureParameters *Pp = &Pic->Pp;
  uint32_t Mpeg1 = (W->Mpeg2 == 0u) ? 1u : 0u;
  uint32_t Structure = Mpeg1 ? 3u : H->Structure;
  uint32_t IsField = (Structure != 3u) ? 1u : 0u;
  char     Type = (H->Type == 1u) ? 'I' : ((H->Type == 2u) ? 'P' : 'B');
  uint32_t Surface = VLM_NOREF;
  uint32_t Fwd = VLM_NOREF;
  uint32_t Bwd = VLM_NOREF;
  uint32_t Skip = 0u;
  uint32_t Second = 0u;
  uint32_t MbW;
  uint32_t MbH;
  uint32_t MbCount;
  uint32_t I;

  if ((H->Type < 1u) || (H->Type > 3u)) {
    snprintf (Why, Cap, "picture %u at byte %u has picture_coding_type %u (only I, P and B are decoded)",
              (unsigned)W->PicIndex, (unsigned)H->At, (unsigned)H->Type);
    return 0;
  }
  if ((Mpeg1 == 0u) && (H->HaveExt == 0u)) {
    snprintf (Why, Cap, "MPEG-2 picture %u at byte %u has no picture coding extension", (unsigned)W->PicIndex,
              (unsigned)H->At);
    return 0;
  }
  memset (Pic, 0, sizeof (*Pic));

  /* 场配对与参考 */
  if ((IsField != 0u) && (W->PendStruct != 0u) && (W->PendStruct != Structure)) {
    Second = 1u;
    Surface = W->PendSurface;
    Skip = W->PendSkip;
    if (Skip == 0u) {
      if (Type == 'P') {
        Fwd = W->PendPrev;
      } else if (Type == 'B') {
        Fwd = W->PendFwd;
        Bwd = W->PendBwd;
      }
    }
    W->PendStruct = 0u;
  } else {
    if ((IsField != 0u) && (W->PendStruct != 0u)) {
      snprintf (Why, Cap, "picture %u is a field of the same parity (picture_structure %u) as the unpaired field before "
                "it", (unsigned)W->PicIndex, (unsigned)Structure);
      return 0;
    }
    if ((Type == 'B') && (W->Anchors < 2u) && (W->ClosedGop == 0u)) {
      Skip = 1u;
    } else if (Type != 'B') {
      uint32_t Prev = W->A1;

      Surface = VlmPickSurface (W->A0, W->A1);
      W->A0 = W->A1;
      W->A1 = Surface;
      W->Anchors++;
      W->PendPrev = (Prev != VLM_NOREF) ? Prev : Surface;
      Fwd = (Type == 'I') ? VLM_NOREF : W->PendPrev;
    } else {
      if (W->A1 == VLM_NOREF) {
        snprintf (Why, Cap, "B picture %u comes before any I or P picture", (unsigned)W->PicIndex);
        return 0;
      }
      Surface = VlmPickSurface (W->A0, W->A1);
      Fwd = (W->A0 != VLM_NOREF) ? W->A0 : W->A1;
      Bwd = W->A1;
    }
    if (IsField != 0u) {
      W->PendStruct = Structure;
      W->PendSurface = Surface;
      W->PendSkip = Skip;
      W->PendFwd = Fwd;
      W->PendBwd = Bwd;
    }
  }

  MbW = (W->Width + 15u) / 16u;
  MbH = ((Mpeg1 != 0u) || (W->ProgSeq != 0u)) ? ((W->Height + 15u) / 16u) : (2u * ((W->Height + 31u) / 32u));
  MbCount = MbW * (MbH >> IsField);

  Pic->Index = W->PicIndex;
  Pic->Type = Type;
  Pic->Mpeg1 = Mpeg1;
  Pic->Structure = Structure;
  Pic->SecondField = Second;
  Pic->Skip = Skip;
  Pic->Surface = Surface;
  Pic->TemporalRef = H->TemporalRef;
  Pic->MbWidth = MbW;
  Pic->MbHeight = MbH;
  Pic->Done = ((Skip == 0u) && ((IsField == 0u) || (Second != 0u))) ? 1u : 0u;
  Pic->OutIndex = (Pic->Done != 0u) ? W->OutCount : VLM_NOREF;
  if (Pic->Done != 0u) {
    W->OutCount++;
  }
  W->PicIndex++;

  /* DXVA_PictureParameters：照 ff_dxva2_mpeg2_fill_picture_parameters */
  Pp->wDecodedPictureIndex = (WORD)Surface;
  Pp->wDeblockedPictureIndex = 0u;
  Pp->wForwardRefPictureIndex = (WORD)((Type == 'I') ? VLM_NOREF : Fwd);
  Pp->wBackwardRefPictureIndex = (WORD)((Type == 'B') ? Bwd : VLM_NOREF);
  Pp->wPicWidthInMBminus1 = (WORD)(MbW - 1u);
  Pp->wPicHeightInMBminus1 = (WORD)((MbH >> IsField) - 1u);
  Pp->bMacroblockWidthMinus1 = 15u;
  Pp->bMacroblockHeightMinus1 = 15u;
  Pp->bBlockWidthMinus1 = 7u;
  Pp->bBlockHeightMinus1 = 7u;
  Pp->bBPPminus1 = 7u;
  Pp->bPicStructure = (BYTE)Structure;
  Pp->bSecondField = (BYTE)Second;
  Pp->bPicIntra = (BYTE)((Type == 'I') ? 1u : 0u);
  Pp->bPicBackwardPrediction = (BYTE)((Type == 'B') ? 1u : 0u);
  Pp->bMVprecisionAndChromaRelation = (BYTE)(((Mpeg1 != 0u) && (H->FullPelFwd != 0u)) ? 2u : 0u);
  Pp->bChromaFormat = (BYTE)((Mpeg1 != 0u) ? 1u : W->ChromaFormat);
  Pp->bPicScanFixed = 1u;
  Pp->bPicScanMethod = (BYTE)((Mpeg1 != 0u) ? 0u : H->AlternateScan);
  if (Mpeg1 != 0u) {
    uint32_t F = (H->Type >= 2u) ? H->FwdCode : 0xFu;
    uint32_t Bk = (H->Type == 3u) ? H->BwdCode : 0xFu;

    Pp->wBitstreamFcodes = (WORD)((F << 12) | (F << 8) | (Bk << 4) | Bk);
    Pp->wBitstreamPCEelements = 0u;
  } else {
    Pp->wBitstreamFcodes = (WORD)((H->FCode[0][0] << 12) | (H->FCode[0][1] << 8) | (H->FCode[1][0] << 4) |
                                  H->FCode[1][1]);
    Pp->wBitstreamPCEelements = (WORD)((H->IntraDcPrecision << 14) | (H->Structure << 12) | (H->TopFieldFirst << 11) |
                                       (H->FramePredFrameDct << 10) | (H->ConcealmentMv << 9) | (H->QScaleType << 8) |
                                       (H->IntraVlcFormat << 7) | (H->AlternateScan << 6) |
                                       (H->RepeatFirstField << 5) | (H->Chroma420Type << 4) |
                                       (H->ProgressiveFrame << 3));
  }

  /* DXVA_QmatrixData：照 ff_dxva2_mpeg2_fill_quantization_matrices，四张都交、都标新 */
  for (I = 0u; I < 4u; I++) {
    unsigned K;

    Pic->Qm.bNewQmatrix[I] = 1u;
    for (K = 0u; K < 64u; K++) {
      Pic->Qm.Qmatrix[I][K] = W->Q[I][K];
    }
  }

  /* DXVA_SliceInfo：照 ff_dxva2_mpeg2_fill_slice，位置相对第一片 */
  Pic->StreamOffset = Starts[0];
  Pic->StreamBytes = End - Starts[0];
  Pic->SliceCount = Count;
  for (I = 0u; I < Count; I++) {
    DXVA_SliceInfo *S = &Pic->Slices[I];
    uint32_t        Next = ((I + 1u) < Count) ? Starts[I + 1u] : End;
    uint32_t        Row = (uint32_t)W->Es[Starts[I] + 3u] - 1u;
    VLM_BITS        B;
    uint32_t        Extra = 0u;
    uint32_t        MbX;
    int             Bad = 0;

    VlmBitsAt (&B, W->Es, End, Starts[I] + 4u);
    S->wVerticalPosition = (WORD)Row;
    S->dwSliceBitsInBuffer = (Next - Starts[I]) * 8u;
    S->dwSliceDataLocation = Starts[I] - Starts[0];
    S->bStartCodeBitOffset = 0u;
    S->bReservedBits = 0u;
    S->wQuantizerScaleCode = (WORD)VlmBits (&B, 5u);
    while ((VlmBits (&B, 1u) != 0u) && (Extra < 64u)) {   /* extra_bit_slice 与 extra_information_slice */
      (void)VlmBits (&B, 8u);
      Extra++;
    }
    S->wMBbitOffset = (WORD)(32u + 5u + 9u * Extra + 1u);
    MbX = Vlm2FirstMbX (&B, &Bad);
    if ((Bad != 0) || (MbX >= MbW)) {
      snprintf (Why, Cap, "picture %u slice %u at byte %u: the first macroblock_address_increment %s",
                (unsigned)Pic->Index, (unsigned)I, (unsigned)Starts[I],
                (Bad != 0) ? "is not a code of table B-1" : "points past the picture width");
      return 0;
    }
    S->wHorizontalPosition = (WORD)MbX;
    S->wNumberMBsInSlice = (WORD)(Row * MbW + MbX);    /* 先记第一个宏块的序号，下面换成个数（ffmpeg 同） */
    S->wBadSliceChopping = 0u;
  }
  for (I = 0u; I < Count; I++) {
    uint32_t First = Pic->Slices[I].wNumberMBsInSlice;
    uint32_t Next = ((I + 1u) < Count) ? Pic->Slices[I + 1u].wNumberMBsInSlice : MbCount;

    Pic->Slices[I].wNumberMBsInSlice = (WORD)((Next > First) ? (Next - First) : 0u);
  }
  return 1;
}

/* 取下一幅图像。回 1 = *Pic 是下一幅；0 = 码流完了；-1 = 码流不合本文件的语法，Why 写位置与字段。 */
static inline int
Vlm2Next (VLM2_WALK *W, VLM2_PIC *Pic, char *Why, size_t Cap)
{
  static uint32_t Starts[VLM2_SLICES_MAX];
  VLM2_HDR        H;
  uint32_t        Count = 0u;
  uint32_t        At;

  memset (&H, 0, sizeof (H));
  Why[0] = '\0';
  for (;;) {
    uint32_t Code;

    if (VlmNextStart (W->Es, W->Bytes, W->Pos, &At) == 0) {
      if (H.Have == 0u) {
        W->Pos = W->Bytes;
        return 0;
      }
      if (Count == 0u) {
        snprintf (Why, Cap, "picture %u at byte %u has no slice before the end of the stream", (unsigned)W->PicIndex,
                  (unsigned)H.At);
        return -1;
      }
      W->Pos = W->Bytes;
      return Vlm2Finish (W, &H, Starts, Count, W->Bytes, Pic, Why, Cap) ? 1 : -1;
    }
    Code = W->Es[At + 3u];
    if ((Count != 0u) && ((Code < 0x01u) || (Code > 0xAFu))) {
      W->Pos = At;
      return Vlm2Finish (W, &H, Starts, Count, At, Pic, Why, Cap) ? 1 : -1;
    }
    W->Pos = At + 4u;
    if (Code == 0xB3u) {
      if (H.Have != 0u) {
        snprintf (Why, Cap, "a sequence header at byte %u comes between picture %u and its slices", (unsigned)At,
                  (unsigned)W->PicIndex);
        return -1;
      }
      if (Vlm2SeqHeader (W, At, Why, Cap) == 0) {
        return -1;
      }
    } else if (Code == 0xB5u) {
      if (Vlm2Extension (W, &H, At, Why, Cap) == 0) {
        return -1;
      }
    } else if (Code == 0xB8u) {
      VLM_BITS B;

      VlmBitsAt (&B, W->Es, W->Bytes, At + 4u);
      (void)VlmBits (&B, 25u);   /* time_code */
      W->ClosedGop = VlmBits (&B, 1u);
    } else if (Code == 0x00u) {
      VLM_BITS B;

      if (H.Have != 0u) {
        snprintf (Why, Cap, "picture %u at byte %u has no slice before the next picture", (unsigned)W->PicIndex,
                  (unsigned)H.At);
        return -1;
      }
      if (W->HaveSeq == 0u) {
        snprintf (Why, Cap, "the picture at byte %u comes before any sequence header", (unsigned)At);
        return -1;
      }
      VlmBitsAt (&B, W->Es, W->Bytes, At + 4u);
      H.Have = 1u;
      H.At = At;
      H.TemporalRef = VlmBits (&B, 10u);
      H.Type = VlmBits (&B, 3u);
      (void)VlmBits (&B, 16u);   /* vbv_delay */
      if ((H.Type == 2u) || (H.Type == 3u)) {
        H.FullPelFwd = VlmBits (&B, 1u);
        H.FwdCode = VlmBits (&B, 3u);
      }
      if (H.Type == 3u) {
        H.FullPelBwd = VlmBits (&B, 1u);
        H.BwdCode = VlmBits (&B, 3u);
      }
    } else if ((Code >= 0x01u) && (Code <= 0xAFu)) {
      if (H.Have == 0u) {
        snprintf (Why, Cap, "a slice at byte %u has no picture header before it", (unsigned)At);
        return -1;
      }
      if (Count >= VLM2_SLICES_MAX) {
        snprintf (Why, Cap, "picture %u has more than %u slices", (unsigned)W->PicIndex, (unsigned)VLM2_SLICES_MAX);
        return -1;
      }
      Starts[Count] = At;
      Count++;
    }
    /* 其余起始码（用户数据、序列结束码、系统层的起始码）不影响图像 */
  }
}

/* ---- VDPU121 作业状态的判定（直接提交组的判据第三条） ------------------------------------------------------ */

/* VDPU121 状态字 0x4DC 的完成位与错误位（内核 driver/video_v121_calc.h 的 RKG_VID_V121_JOB_DONE_BIT、
   RKG_VID_V121_JOB_ERR_MASK：bit5、6、8、12、13，bit13 是硬件超时）。0xE08 的 LegLast 是 ISR 判过的这个字的原值。 */
#define VLM_DONE_BIT       0x00000010u
#define VLM_ERR_MASK       0x00003160u

#define VLM_LEG_OK          0u   /* 完成数增加、失败与超时计数不增、有完成位、没有错误位 */
#define VLM_LEG_NO_SEGMENT  1u   /* 0xE08 没读到，或读数没有 VDPU121 一段（版本 5 之前） */
#define VLM_LEG_FAIL        2u   /* LegFail 增加 */
#define VLM_LEG_TIMEOUT     3u   /* LegTimeout 增加 */
#define VLM_LEG_ERROR_BITS  4u   /* LegLast 有错误位 */
#define VLM_LEG_NOT_DONE    5u   /* LegLast 没有完成位 */
#define VLM_LEG_NOT_RUN     6u   /* LegDone 没有增加：VDPU121 上没有作业完成 */

/* 一个作业前后两次读数的判定，按 NO_SEGMENT、FAIL、TIMEOUT、NOT_RUN、ERROR_BITS、NOT_DONE 的次序取第一条不成立的。
   HaveSegment 为 0 表示两次读数有一次没读到或没有 VDPU121 一段（调用方按共享头的版本 5 与长度 264 判）。
   LegDone 是驱动在 VDPU121 引擎上报完成的次数（driver/escape.c，VidJobDone）：作业提交到了别的节点的上下文时，驱动
   按单元号不符拒绝它、在那个节点上按序完成（driver/vdec.c 的提交校验），VDPU121 的三个计数都不动、LegLast 仍是上一个
   作业的状态字，只有完成数能看出这个作业没有到 VDPU121。 */
static inline uint32_t
VlmLegVerdict (int HaveSegment, uint32_t DoneBefore, uint32_t DoneAfter, uint32_t FailBefore, uint32_t FailAfter,
               uint32_t TimeoutBefore, uint32_t TimeoutAfter, uint32_t Last)
{
  if (HaveSegment == 0) {
    return VLM_LEG_NO_SEGMENT;
  }
  if (FailAfter != FailBefore) {
    return VLM_LEG_FAIL;
  }
  if (TimeoutAfter != TimeoutBefore) {
    return VLM_LEG_TIMEOUT;
  }
  if (DoneAfter == DoneBefore) {
    return VLM_LEG_NOT_RUN;
  }
  if ((Last & VLM_ERR_MASK) != 0u) {
    return VLM_LEG_ERROR_BITS;
  }
  if ((Last & VLM_DONE_BIT) == 0u) {
    return VLM_LEG_NOT_DONE;
  }
  return VLM_LEG_OK;
}

static inline const char *
VlmLegVerdictName (uint32_t V)
{
  switch (V) {
  case VLM_LEG_OK:         return "ok";
  case VLM_LEG_NO_SEGMENT: return "no VDPU121 segment in VIDEO_STATE";
  case VLM_LEG_FAIL:       return "LegFail rose";
  case VLM_LEG_TIMEOUT:    return "LegTimeout rose";
  case VLM_LEG_ERROR_BITS: return "LegLast has an error bit (mask 0x3160)";
  case VLM_LEG_NOT_DONE:   return "LegLast has no done bit (0x10)";
  case VLM_LEG_NOT_RUN:    return "LegDone did not rise (no job finished on VDPU121)";
  default:                 return "?";
  }
}

/* ---- 输出比对（MPEG-1/2 与 MPEG-4 共用） -------------------------------------------------------------------- */

/* 一帧 NV12 的可见区：亮度与色度各自的起点与行距（原生缓冲、D3D11 暂存纹理与 D3D9 锁定的表面都这样描述）。 */
typedef struct {
  const uint8_t *Y;
  uint32_t       YPitch;
  const uint8_t *Uv;
  uint32_t       UvPitch;
  uint32_t       Width;
  uint32_t       Height;
} VLM_VIEW;

/* CRC32（多项式 0xEDB88320、初值与末了取反由调用方做），与生成期望值时的算法相同。 */
static inline uint32_t
VlmCrcUpdate (uint32_t Crc, const uint8_t *P, size_t N)
{
  size_t   I;
  unsigned Bit;

  for (I = 0u; I < N; I++) {
    Crc ^= P[I];
    for (Bit = 0u; Bit < 8u; Bit++) {
      Crc = ((Crc & 1u) != 0u) ? ((Crc >> 1) ^ 0xEDB88320u) : (Crc >> 1);
    }
  }
  return Crc;
}

/* 可见区的 CRC32：先 Height 行亮度、每行 Width 字节，再 (Height+1)/2 行色度、每行按偶数取整的 Width 字节。 */
static inline uint32_t
VlmViewCrc (const VLM_VIEW *V)
{
  uint32_t Crc = 0xFFFFFFFFu;
  uint32_t Cw2 = ((V->Width + 1u) / 2u) * 2u;
  uint32_t Row;

  for (Row = 0u; Row < V->Height; Row++) {
    Crc = VlmCrcUpdate (Crc, V->Y + (size_t)Row * V->YPitch, V->Width);
  }
  for (Row = 0u; Row < (V->Height + 1u) / 2u; Row++) {
    Crc = VlmCrcUpdate (Crc, V->Uv + (size_t)Row * V->UvPitch, Cw2);
  }
  return Crc ^ 0xFFFFFFFFu;
}

/* 每帧的块数：亮度 16x16 块，加 Cb、Cr 各一组 8x8 块（色度平面宽高按 2 向上取整）。 */
static inline uint32_t
VlmBlockCount (uint32_t W, uint32_t H)
{
  uint32_t Cw = (W + 1u) / 2u;
  uint32_t Ch = (H + 1u) / 2u;

  return ((W + 15u) / 16u) * ((H + 15u) / 16u) + 2u * ((Cw + 7u) / 8u) * ((Ch + 7u) / 8u);
}

/* 第 Index 块的平面名、块列、块行与可见样本数。 */
static inline void
VlmBlockWhere (uint32_t W, uint32_t H, uint32_t Index, const char **Plane, uint32_t *Bx, uint32_t *By,
               uint32_t *Samples)
{
  uint32_t Lw = (W + 15u) / 16u;
  uint32_t Lh = (H + 15u) / 16u;
  uint32_t Cw = (W + 1u) / 2u;
  uint32_t Ch = (H + 1u) / 2u;
  uint32_t Bw = (Cw + 7u) / 8u;
  uint32_t Bh = (Ch + 7u) / 8u;
  uint32_t Size;
  uint32_t Pw;
  uint32_t Ph;

  if (Index < Lw * Lh) {
    *Plane = "y";
    Size = 16u;
    Pw = W;
    Ph = H;
    *Bx = Index % Lw;
    *By = Index / Lw;
  } else {
    Index -= Lw * Lh;
    *Plane = (Index < Bw * Bh) ? "cb" : "cr";
    Index %= (Bw * Bh);
    Size = 8u;
    Pw = Cw;
    Ph = Ch;
    *Bx = Index % Bw;
    *By = Index / Bw;
  }
  *Samples = (((*Bx + 1u) * Size <= Pw) ? Size : (Pw - *Bx * Size)) *
             (((*By + 1u) * Size <= Ph) ? Size : (Ph - *By * Size));
}

/* 第 Index 块的样本和（块序见 VlmBlockWhere；色度是 NV12 交错平面里 Cb 或 Cr 那一半）。 */
static inline uint32_t
VlmBlockSum (const VLM_VIEW *V, uint32_t Index)
{
  const char *Plane;
  uint32_t    Bx;
  uint32_t    By;
  uint32_t    Samples;
  uint32_t    Size;
  uint32_t    Pw;
  uint32_t    Ph;
  uint32_t    X;
  uint32_t    Y;
  uint32_t    Sum = 0u;

  VlmBlockWhere (V->Width, V->Height, Index, &Plane, &Bx, &By, &Samples);
  if (Plane[0] == 'y') {
    Size = 16u;
    Pw = V->Width;
    Ph = V->Height;
    for (Y = By * Size; (Y < (By + 1u) * Size) && (Y < Ph); Y++) {
      for (X = Bx * Size; (X < (Bx + 1u) * Size) && (X < Pw); X++) {
        Sum += V->Y[(size_t)Y * V->YPitch + X];
      }
    }
  } else {
    uint32_t C = (Plane[1] == 'b') ? 0u : 1u;

    Size = 8u;
    Pw = (V->Width + 1u) / 2u;
    Ph = (V->Height + 1u) / 2u;
    for (Y = By * Size; (Y < (By + 1u) * Size) && (Y < Ph); Y++) {
      for (X = Bx * Size; (X < (Bx + 1u) * Size) && (X < Pw); X++) {
        Sum += V->Uv[(size_t)Y * V->UvPitch + 2u * X + C];
      }
    }
  }
  return Sum;
}

/* 一帧的比对结果。Close 为 1 即输出这一条判据成立；Exact 另记与参照逐位相同。Worst* 是差（按块内样本平均）
   最大的那一块，写进 INFO 与 FAIL 行。 */
typedef struct {
  uint32_t Crc;
  int      Exact;
  int      Close;
  uint32_t Blocks;
  uint32_t BadBlocks;      /* 超过容差的块数 */
  uint32_t WorstIndex;
  uint32_t WorstGot;
  uint32_t WorstExp;
  uint32_t WorstSamples;
} VLM_CHECK;

/* 与期望值比一帧：CRC32 相同即逐位相同；块样本和逐块比，差不超过块内样本数的 2 倍算在容差之内。 */
static inline void
VlmCheck (const VLM_VIEW *V, uint32_t ExpCrc, const uint16_t *ExpSums, VLM_CHECK *C)
{
  uint32_t I;
  uint64_t WorstScaled = 0u;     /* |差| × 256 / 样本数 */

  memset (C, 0, sizeof (*C));
  C->Crc = VlmViewCrc (V);
  C->Exact = (C->Crc == ExpCrc) ? 1 : 0;
  C->Blocks = VlmBlockCount (V->Width, V->Height);
  for (I = 0u; I < C->Blocks; I++) {
    const char *Plane;
    uint32_t    Bx;
    uint32_t    By;
    uint32_t    Samples;
    uint32_t    Got = VlmBlockSum (V, I);
    uint32_t    Exp = ExpSums[I];
    uint32_t    Diff = (Got > Exp) ? (Got - Exp) : (Exp - Got);
    uint64_t    Scaled;

    VlmBlockWhere (V->Width, V->Height, I, &Plane, &Bx, &By, &Samples);
    if (Diff > 2u * Samples) {
      C->BadBlocks++;
    }
    Scaled = ((uint64_t)Diff * 256u) / ((Samples != 0u) ? Samples : 1u);
    if ((I == 0u) || (Scaled > WorstScaled)) {
      WorstScaled = Scaled;
      C->WorstIndex = I;
      C->WorstGot = Got;
      C->WorstExp = Exp;
      C->WorstSamples = Samples;
    }
  }
  C->Close = (C->BadBlocks == 0u) ? 1 : 0;
}

/* 一幅 MPEG-1/2 图像交给内核的那几个场寄存器（写表里的下一值）：寄存器 57（隔行、场结构、顶场、B、inter 五位）、
   63（输出亮度地址，底场加一行）、120（宏块数与场图的场序位 bit5、交替扫描 bit6）、131、148（前向两个参考）、
   134、135（后向两个参考）。判读开发板读数时看的就是这几个值。 */
typedef struct {
  uint32_t R57, R63, R120, R131, R148, R134, R135;
} VLM2_FIELD_REGS;

/* 上表的一行文字：寄存器原值与五个场位、寄存器 120 的两个位与宏块数。位的位置见寄存器库的 vdpu121_regs.h
   （57 的 bit17 interlace、bit16 fieldmode、bit13 topfield、bit15 b、bit14 inter；120 的 bit5 topfieldfirst、
   bit6 alt_scan、bit31:23 mb width、bit18:11 mb height）。Cap 不够时截断。Out 至少要 1 字节。 */
static inline void
Vlm2FieldText (const VLM2_FIELD_REGS *F, char *Out, size_t Cap)
{
  if ((Out == NULL) || (Cap == 0u)) {
    return;
  }
  snprintf (Out, Cap,
            "r57=0x%08X (interlace %u fieldmode %u topfield %u b %u inter %u) r63=0x%08X r120=0x%08X "
            "(topfieldfirst %u alt_scan %u mb %ux%u) r131=0x%08X r148=0x%08X r134=0x%08X r135=0x%08X",
            (unsigned)F->R57, (unsigned)((F->R57 >> 17) & 1u), (unsigned)((F->R57 >> 16) & 1u),
            (unsigned)((F->R57 >> 13) & 1u), (unsigned)((F->R57 >> 15) & 1u), (unsigned)((F->R57 >> 14) & 1u),
            (unsigned)F->R63, (unsigned)F->R120, (unsigned)((F->R120 >> 5) & 1u),
            (unsigned)((F->R120 >> 6) & 1u), (unsigned)((F->R120 >> 23) & 0x1FFu),
            (unsigned)((F->R120 >> 11) & 0xFFu), (unsigned)F->R131, (unsigned)F->R148, (unsigned)F->R134,
            (unsigned)F->R135);
}

/* "哪几行从来没被写过"的审计：底色是填充值、整行（可见的 Width 个字节）都还是它时，这一行算没被写过。场图的第二场
   只写自己那些行（顶场写偶数行、底场写奇数行），色度起始行由硬件按寄存器 120 的场序位自己算，写错时留下的就是
   这些底色行。行号从 0 起按帧的行计，偶数行与奇数行分开数（前一场与后一场各写一半时这两个数最能说明问题）。 */
typedef struct {
  uint32_t YLines, YFillEven, YFillOdd;     /* 亮度：总行数与仍是填充值的偶数行、奇数行 */
  uint32_t UvLines, UvFillEven, UvFillOdd;  /* 色度：同上（NV12 交错平面的一行是 Width 个字节） */
} VLM_FILL;

/* 按每行可见的 Width 个字节数审计一张帧。V 或 F 为 NULL 时什么也不做。 */
static inline void
VlmFillAudit (const VLM_VIEW *V, uint8_t Fill, VLM_FILL *F)
{
  uint32_t Row;
  uint32_t Col;

  if ((V == NULL) || (F == NULL)) {
    return;
  }
  memset (F, 0, sizeof (*F));
  F->YLines = V->Height;
  F->UvLines = (V->Height + 1u) / 2u;
  for (Row = 0u; Row < F->YLines; Row++) {
    const uint8_t *P = V->Y + (size_t)Row * V->YPitch;

    for (Col = 0u; Col < V->Width; Col++) {
      if (P[Col] != Fill) {
        break;
      }
    }
    if (Col == V->Width) {
      if ((Row & 1u) == 0u) {
        F->YFillEven++;
      } else {
        F->YFillOdd++;
      }
    }
  }
  for (Row = 0u; Row < F->UvLines; Row++) {
    const uint8_t *P = V->Uv + (size_t)Row * V->UvPitch;

    for (Col = 0u; Col < V->Width; Col++) {
      if (P[Col] != Fill) {
        break;
      }
    }
    if (Col == V->Width) {
      if ((Row & 1u) == 0u) {
        F->UvFillEven++;
      } else {
        F->UvFillOdd++;
      }
    }
  }
}

/* 审计的一行文字（判读用）："y 3/256 fill (even 1, odd 2), uv 64/128 fill (even 0, odd 64)"。Cap 不够时截断。
   Out 至少要 1 字节。 */
static inline void
VlmFillAuditText (const VLM_FILL *F, char *Out, size_t Cap)
{
  if ((Out == NULL) || (Cap == 0u)) {
    return;
  }
  snprintf (Out, Cap, "y %u/%u fill (even %u, odd %u), uv %u/%u fill (even %u, odd %u)",
            (unsigned)(F->YFillEven + F->YFillOdd), (unsigned)F->YLines, (unsigned)F->YFillEven,
            (unsigned)F->YFillOdd, (unsigned)(F->UvFillEven + F->UvFillOdd), (unsigned)F->UvLines,
            (unsigned)F->UvFillEven, (unsigned)F->UvFillOdd);
}

/* 超出容差的块逐个写成一行（判读用）：每块 "<平面><块列>,<块行>:<样本和之差>"，平面是 y、cb、cr，差是输出减期望，
   项之间一个空格。至多写 Max 块，其余只计数；Cap 不够时停在最后一个完整的项之后。返回超差的块数（与 VlmCheck 的
   BadBlocks 同一口径：差的绝对值大于块内样本数的 2 倍）。Out 至少要 1 字节。 */
static inline uint32_t
VlmBadBlockList (const VLM_VIEW *V, const uint16_t *ExpSums, uint32_t Max, char *Out, size_t Cap)
{
  uint32_t Blocks = VlmBlockCount (V->Width, V->Height);
  uint32_t Bad = 0u;
  uint32_t Listed = 0u;
  size_t   Len = 0u;
  uint32_t I;

  Out[0] = '\0';
  for (I = 0u; I < Blocks; I++) {
    const char *Plane;
    uint32_t    Bx;
    uint32_t    By;
    uint32_t    Samples;
    uint32_t    Got = VlmBlockSum (V, I);
    uint32_t    Exp = ExpSums[I];
    uint32_t    Diff = (Got > Exp) ? (Got - Exp) : (Exp - Got);
    char        Item[48];
    int         N;

    VlmBlockWhere (V->Width, V->Height, I, &Plane, &Bx, &By, &Samples);
    if (Diff <= 2u * Samples) {
      continue;
    }
    Bad++;
    if (Listed >= Max) {
      continue;
    }
    N = snprintf (Item, sizeof (Item), "%s%s%u,%u:%s%u", (Listed != 0u) ? " " : "", Plane, (unsigned)Bx, (unsigned)By,
                  (Got >= Exp) ? "+" : "-", (unsigned)Diff);
    if ((N <= 0) || (Len + (size_t)N + 1u > Cap)) {
      Listed = Max;          /* 放不下：后面的只计数 */
      continue;
    }
    memcpy (Out + Len, Item, (size_t)N + 1u);
    Len += (size_t)N;
    Listed++;
  }
  return Bad;
}

/* 比对结果的一句英文（INFO 与 FAIL 行共用）：CRC、是否逐位相同、超差块数与最差的一块。 */
static inline void
VlmCheckText (const VLM_CHECK *C, uint32_t W, uint32_t H, uint32_t ExpCrc, char *Out, size_t Cap)
{
  const char *Plane;
  uint32_t    Bx;
  uint32_t    By;
  uint32_t    Samples;

  VlmBlockWhere (W, H, C->WorstIndex, &Plane, &Bx, &By, &Samples);
  snprintf (Out, Cap, "crc 0x%08X expected 0x%08X (%s); %u of %u block(s) beyond the tolerance (2 per sample); worst "
            "block %s (%u,%u): sum %u expected %u over %u sample(s)", C->Crc, ExpCrc,
            (C->Exact != 0) ? "bit-exact" : "differs", (unsigned)C->BadBlocks, (unsigned)C->Blocks, Plane,
            (unsigned)Bx, (unsigned)By, (unsigned)C->WorstGot, (unsigned)C->WorstExp, (unsigned)C->WorstSamples);
}

#endif /* VDECPROBE_MPEG2_H */
