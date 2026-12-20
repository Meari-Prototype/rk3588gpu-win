/*
 * gpu-win/mesa/tests/vdecprobe/vdecprobe_hevc.h：解码探针的 HEVC 纯逻辑，第一、二部分。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 本文件只做不依赖设备的工作：
 *   - 按 Annex B 拆 NAL：三字节或四字节起始码，读 NAL 头（forbidden_zero_bit、
 *     nal_unit_type、nuh_layer_id、nuh_temporal_id_plus1），给出每个 NAL 在缓冲里的位置；
 *     找参数集时跳过 VPS（类型 32）、AUD、SEI 与片段，只取第一段 SPS 与第一段 PPS。
 *   - 去防竞争字节；读 profile_tier_level，只留 general 层的 profile、tier 与 level。
 *   - SPS：尺寸与裁剪窗口、位深、POC 位数、解码缓冲数、CTB 与变换块尺寸、缩放表开关、
 *     PCM 参数、短期参考集（含 inter_ref_pic_set_prediction_flag，按 7.4.8 推出每个集合的
 *     DeltaPocS0/S1 与两个“用于本帧”标志）、长期参考、VUI（只为走过它而读，值不保存）、
 *     扩展标志（任何一个扩展为 1 时拒绝，字段名与取值写进 Err）。
 *   - PPS：tile 的列数与行数、均匀与非均匀的列宽与行高、缩放表，以及片头要用的开关、
 *     默认参考数与偏移。
 *   - 缩放表：缺省表、预测与显式三种写法，按 7.4.3.2.1.2 推出最终列表；4x4 与 8x8 的
 *     上右对角扫描次序按 6.5.3 的 (6-11) 用代码生成。
 *   - 片头（7.3.7.1，到长期参考与 slice_temporal_mvp_enabled_flag 为止，含防竞争字节）：
 *     first_slice_segment_in_pic_flag、no_output_of_prior_pics_flag、pps_id、依赖片段、
 *     slice_segment_address、num_extra_slice_header_bits 的保留位、slice_type、
 *     pic_output_flag、colour_plane_id、POC 低位、短期参考集的三种写法（SPS 下标、显式、
 *     显式且帧间预测，后者含 delta_idx_minus1）、长期参考的两种写法（lt_idx_sps 与显式、
 *     delta_poc_msb_present_flag），以及片头参考集位数与 DXVA 的两项核对。
 *   - POC（8.3.1）：IDR、IRAP 的 no_output_of_prior_pics_flag、POC 低位的回绕与高位段。
 *   - 参考集与 DPB（8.3.2）：由片头的短期集合、长期参考与 DPB 推出
 *     RefPicSetStCurrBefore/After 与 RefPicSetLtCurr（下标指 RefPicList，0xFF 无效），
 *     参考缺失时拒绝；DPB 表项保存表面号、POC 与长期标志。
 *   - 表面分配：从 17 个表面的池里取一个没有被 DPB 占用的号。
 *   - 三种 DXVA 结构：按 SDK 的 um/dxva.h 填写 DXVA_PicParams_HEVC、DXVA_Qmatrix_HEVC
 *     与 DXVA_Slice_HEVC_Short；每帧只把这一帧的片段 NAL 排成这一帧的码流缓冲（三字节
 *     起始码、首尾相接），并核对片表的位置与长度覆盖整段缓冲。
 *
 * 缺省缩放表取自 mesa 的 src/vulkan/runtime/vk_video.c 的 h265_scaling_list_default
 * （Copyright © 2021 Red Hat，MIT 许可；许可全文见该文件头）。数值与 H.265 表 7-5、
 * 表 7-6 逐项相同；本文件按扫描位置 i 存放（表 7-5、表 7-6 与 DXVA_Qmatrix_HEVC 的次序），
 * 与光栅次序 (x, y) 的换算用 HpheDiagScan。
 *
 * 语法与语义按 ITU-T H.265 (01/2026) 的 7.3.1.2、7.3.2.2.1、7.3.2.3.1、7.3.3、7.3.4、
 * 7.3.7、7.4.3.2.1.2、7.4.8、8.3.1、8.3.2、6.5.3 与附录 E.2。DXVA 各字段的语义按 SDK 的
 * um/dxva.h 与 mesa 的 d3d12_video_dec_hevc.cpp。本文件不取用 MPP 的解析器、成品缩放表与
 * 对角扫描表。
 *
 * 本文件只有纯函数：不调系统接口、不分配内存、不写日志、没有全局可写状态、不建窗口或
 * 绘制，缓冲由调用方给出。出错时由调用方写原因，Err 里带字段名与取值；截断时的取值是
 * 读不出来的那一位的位置。探针与单测两处以 /W4 /WX 编译，函数写成 static inline 以免
 * 未用到时报未使用函数。程序输出的字符串用英文。
 */

#ifndef VDECPROBE_HEVC_H
#define VDECPROBE_HEVC_H

#include <windows.h>
#include <dxva.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

enum {
  HPHE_OK              = 0,
  HPHE_ERR_TRUNC       = 1, /* 比特流在语法元素中间结束 */
  HPHE_ERR_SYNTAX      = 2, /* 保留位、标识或取值范围不合法 */
  HPHE_ERR_UNSUPPORTED = 3, /* 码流用了本探针不解析的取值（参数集扩展） */
  HPHE_ERR_RANGE       = 4, /* 取值超出规范或本文件的表容量 */
  HPHE_ERR_SMALL       = 5, /* 调用方给的 RBSP 缓冲装不下 */
  HPHE_ERR_STATE       = 6  /* DPB 里找不到片头参考的图，或参考项不一致 */
};

#define HPHE_NAL_VPS          32u /* video_parameter_set_rbsp()，跳过不解析 */
#define HPHE_NAL_SPS          33u
#define HPHE_NAL_PPS          34u
#define HPHE_NAL_EOS          36u /* end_of_sequence_rbsp()：之后的 CRA 的 NoRaslOutputFlag 为 1 */
#define HPHE_NAL_EOB          37u /* end_of_bitstream_rbsp()：同上 */
#define HPHE_MAX_SUB_LAYERS    7u /* sps_max_sub_layers_minus1 最大 6 */
#define HPHE_MAX_RPS          64u /* num_short_term_ref_pic_sets 最大 64 */
#define HPHE_MAX_RPS_PICS     16u /* 一个集合的短期参考个数上限 */
#define HPHE_MAX_LT_SPS       32u /* num_long_term_ref_pics_sps 最大 32 */
#define HPHE_MAX_TILE_COLS    20u /* num_tile_columns_minus1 最大 19 */
#define HPHE_MAX_TILE_ROWS    22u /* num_tile_rows_minus1 最大 21 */
#define HPHE_MAX_COEF         64u /* 一张缩放表最多 64 个系数 */

/* 出错时的字段与取值。Code 为 HPHE_OK 时 Field 为 NULL。 */
typedef struct {
  int         Code;
  const char *Field;
  uint32_t    Value;
} HPHE_ERR;

static inline void
HpheErrSet (HPHE_ERR *Err, int Code, const char *Field, uint32_t Value)
{
  if (Err != NULL) {
    Err->Code  = Code;
    Err->Field = Field;
    Err->Value = Value;
  }
}

static inline void
HpheErrClear (HPHE_ERR *Err)
{
  HpheErrSet (Err, HPHE_OK, NULL, 0u);
}

/* ---- 位读取器 ---------------------------------------------------------------------------------------------------- */

typedef struct {
  const uint8_t *Data;
  size_t         Bytes;
  size_t         BitPos;   /* 下一个要读的位 */
  int            Err;
  const char    *ErrField; /* 出错时正在读的语法元素 */
  uint32_t       ErrValue; /* 截断时为 BitPos，其余为不合法的取值 */
} HPHE_BITS;

static inline void
HpheBitsInit (HPHE_BITS *R, const uint8_t *Data, size_t Bytes)
{
  R->Data     = Data;
  R->Bytes    = Bytes;
  R->BitPos   = 0u;
  R->Err      = HPHE_OK;
  R->ErrField = NULL;
  R->ErrValue = 0u;
}

/* 只在还没有错误时记下第一个错误；之后的读取不再前进。 */
static inline void
HpheBitsErr (HPHE_BITS *R, int Code, const char *Field, uint32_t Value)
{
  if (R->Err == HPHE_OK) {
    R->Err      = Code;
    R->ErrField = Field;
    R->ErrValue = Value;
  }
}

/* 读 Count 位，高位在前。Count 不超过 32。 */
static inline uint32_t
HpheReadBits (HPHE_BITS *R, const char *Field, unsigned Count)
{
  uint32_t Value = 0;
  unsigned I;

  if (R->Err != HPHE_OK) {
    return 0;
  }
  if (Count > 32u) {
    HpheBitsErr (R, HPHE_ERR_SYNTAX, Field, Count);
    return 0;
  }
  if ((R->BitPos + Count) > (R->Bytes * 8u)) {
    HpheBitsErr (R, HPHE_ERR_TRUNC, Field, (uint32_t)R->BitPos);
    return 0;
  }
  for (I = 0; I < Count; I++) {
    size_t Pos = R->BitPos + I;
    Value = (Value << 1) | ((uint32_t)((R->Data[Pos >> 3] >> (7u - (unsigned)(Pos & 7u))) & 1u));
  }
  R->BitPos += Count;
  return Value;
}

/* 跳过 Count 位（只用于 profile_tier_level 的固定长度段）。 */
static inline void
HpheSkipBits (HPHE_BITS *R, const char *Field, uint32_t Count)
{
  while (Count > 32u) {
    (void)HpheReadBits (R, Field, 32);
    Count -= 32u;
  }
  (void)HpheReadBits (R, Field, Count);
}

/* 无符号指数哥伦布 ue(v)。 */
static inline uint32_t
HpheReadUe (HPHE_BITS *R, const char *Field)
{
  unsigned Zeros = 0;
  uint64_t Value;

  while (HpheReadBits (R, Field, 1) == 0u) {
    if (R->Err != HPHE_OK) {
      return 0;
    }
    Zeros++;
    if (Zeros > 31u) {
      HpheBitsErr (R, HPHE_ERR_SYNTAX, Field, Zeros);
      return 0;
    }
  }
  if (R->Err != HPHE_OK) {
    return 0;
  }
  Value = ((1ull << Zeros) - 1ull) + (uint64_t)HpheReadBits (R, Field, Zeros);
  if (Value > 0xFFFFFFFFull) {
    HpheBitsErr (R, HPHE_ERR_SYNTAX, Field, 0xFFFFFFFFu);
    return 0;
  }
  return (uint32_t)Value;
}

/* 有符号指数哥伦布 se(v)。 */
static inline int32_t
HpheReadSe (HPHE_BITS *R, const char *Field)
{
  uint32_t Code = HpheReadUe (R, Field);
  int64_t  Value;

  if (R->Err != HPHE_OK) {
    return 0;
  }
  if ((Code & 1u) != 0u) {
    Value = ((int64_t)Code + 1) / 2;
  } else {
    Value = -((int64_t)Code / 2);
  }
  if ((Value > 0x7FFFFFFFll) || (Value < -0x80000000ll)) {
    HpheBitsErr (R, HPHE_ERR_SYNTAX, Field, 0x7FFFFFFFu);
    return 0;
  }
  return (int32_t)Value;
}

/* ---- NAL 切分与去防竞争字节 ------------------------------------------------------------------------------------ */

/*
 * 一个 NAL 在原始字节流里的位置：StartCode 是起始码第一个字节（00 00 01 或 00 00 00 01），
 * Header 是 NAL 头第一个字节，Payload 是两字节头之后的第一个字节，End 是下一个起始码或
 * 数据末尾。Type、Layer、Tid 取自 NAL 头。
 */
typedef struct {
  size_t   StartCode;
  size_t   Header;
  size_t   Payload;
  size_t   End;
  uint32_t Type;
  uint32_t Layer;
  uint32_t Tid;   /* nuh_temporal_id_plus1，1 表示 TemporalId 0 */
} HPHE_NAL;

/* 从 From 起找起始码。找到时返回 1 并写 At；没有时返回 0。 */
static inline int
HpheFindStartCode (const uint8_t *Data, size_t Bytes, size_t From, size_t *At)
{
  size_t I;

  if (Bytes < 3u) {
    return 0;
  }
  for (I = From; (I + 3u) <= Bytes; I++) {
    if ((Data[I] != 0u) || (Data[I + 1u] != 0u)) {
      continue;
    }
    if (Data[I + 2u] == 1u) {
      *At = I;
      return 1;
    }
    if (((I + 4u) <= Bytes) && (Data[I + 2u] == 0u) && (Data[I + 3u] == 1u)) {
      *At = I;
      return 1;
    }
  }
  return 0;
}

/* 读两字节 NAL 头并核对 forbidden_zero_bit 与 nuh_temporal_id_plus1。 */
static inline int
HpheNalHeader (const uint8_t *Data, size_t Bytes, uint32_t *Type, uint32_t *Layer,
               uint32_t *Tid, HPHE_ERR *Err)
{
  HpheErrClear (Err);
  if (Bytes < 2u) {
    HpheErrSet (Err, HPHE_ERR_TRUNC, "nal_unit_header", (uint32_t)Bytes);
    return HPHE_ERR_TRUNC;
  }
  if ((Data[0] & 0x80u) != 0u) {
    HpheErrSet (Err, HPHE_ERR_SYNTAX, "forbidden_zero_bit", 1u);
    return HPHE_ERR_SYNTAX;
  }
  *Type  = ((uint32_t)Data[0] >> 1) & 0x3Fu;
  *Layer = (((uint32_t)Data[0] & 1u) << 5) | ((uint32_t)Data[1] >> 3);
  *Tid   = (uint32_t)Data[1] & 0x07u;
  if (*Tid == 0u) {
    HpheErrSet (Err, HPHE_ERR_SYNTAX, "nuh_temporal_id_plus1", 0u);
    return HPHE_ERR_SYNTAX;
  }
  return HPHE_OK;
}

/*
 * 拆 Annex B 字节流。第一个起始码之前的字节必须全是 0x00（leading_zero_8bits）；
 * 每个 NAL 从起始码之后的两字节头开始；缓冲里没有起始码、NAL 头不完整、NAL 个数
 * 超过 Cap 时都报错。Count 只在成功时写出。
 */
static inline int
HpheSplitAnnexB (const uint8_t *Data, size_t Bytes, HPHE_NAL *Nals, uint32_t Cap,
                 uint32_t *Count, HPHE_ERR *Err)
{
  size_t   Start;
  size_t   Header;
  size_t   Next;
  uint32_t N = 0u;
  size_t   I;

  HpheErrClear (Err);
  if (Count != NULL) {
    *Count = 0u;
  }
  if (Bytes == 0u) {
    HpheErrSet (Err, HPHE_ERR_TRUNC, "access unit", 0u);
    return HPHE_ERR_TRUNC;
  }
  if (HpheFindStartCode (Data, Bytes, 0u, &Start) == 0) {
    HpheErrSet (Err, HPHE_ERR_SYNTAX, "start code", 0u);
    return HPHE_ERR_SYNTAX;
  }
  for (I = 0u; I < Start; I++) {
    if (Data[I] != 0u) {
      HpheErrSet (Err, HPHE_ERR_SYNTAX, "leading_zero_8bits", Data[I]);
      return HPHE_ERR_SYNTAX;
    }
  }
  while (HpheFindStartCode (Data, Bytes, Start, &Start) != 0) {
    Header = Start + ((Data[Start + 2u] == 1u) ? 3u : 4u);
    if ((Header + 2u) > Bytes) {
      HpheErrSet (Err, HPHE_ERR_TRUNC, "nal_unit_header", (uint32_t)Header);
      return HPHE_ERR_TRUNC;
    }
    if (HpheFindStartCode (Data, Bytes, Header + 1u, &Next) == 0) {
      Next = Bytes;
    }
    if ((Nals != NULL) && (N >= Cap)) {
      HpheErrSet (Err, HPHE_ERR_SMALL, "nal count", N + 1u);
      return HPHE_ERR_SMALL;
    }
    if (Nals != NULL) {
      HPHE_NAL *Nal = &Nals[N];
      int       Rc = HpheNalHeader (Data + Header, Next - Header, &Nal->Type, &Nal->Layer,
                                    &Nal->Tid, Err);

      if (Rc != HPHE_OK) {
        return Rc;
      }
      Nal->StartCode = Start;
      Nal->Header    = Header;
      Nal->Payload   = Header + 2u;
      Nal->End       = Next;
    }
    N++;
    Start = Next;
    if (Start >= Bytes) {
      break;
    }
  }
  if (Count != NULL) {
    *Count = N;
  }
  return HPHE_OK;
}

/*
 * 去掉防竞争字节：两个 0x00 之后的 0x03 丢掉。Dst 的容量必须不小于 Bytes，去掉字节后
 * 的长度只会更短；OutBytes 给出实际长度。
 */
static inline int
HpheUnescape (const uint8_t *Src, size_t Bytes, uint8_t *Dst, size_t Cap, size_t *OutBytes,
              HPHE_ERR *Err)
{
  size_t   I;
  size_t   Out = 0u;
  unsigned Zeros = 0u;

  HpheErrClear (Err);
  for (I = 0u; I < Bytes; I++) {
    uint8_t B = Src[I];

    if ((Zeros >= 2u) && (B == 0x03u)) {
      Zeros = 0u;
      continue;
    }
    if (Out >= Cap) {
      HpheErrSet (Err, HPHE_ERR_SMALL, "rbsp buffer", (uint32_t)Cap);
      return HPHE_ERR_SMALL;
    }
    Dst[Out] = B;
    Out++;
    if (B == 0u) {
      Zeros++;
    } else {
      Zeros = 0u;
    }
  }
  if (OutBytes != NULL) {
    *OutBytes = Out;
  }
  return HPHE_OK;
}

/*
 * 在 NAL 表里找第一段 SPS 与第一段 PPS。VPS（类型 32）、AUD、SEI、填充与片段都不取；
 * 两者都找到时返回 1 并写下标，否则返回 0。缺哪一段时怎么拒绝由调用方决定。
 */
static inline int
HpheFindParamSet (const HPHE_NAL *Nals, uint32_t Count, uint32_t *SpsIndex, uint32_t *PpsIndex)
{
  uint32_t I;
  int      HasSps = 0;
  int      HasPps = 0;

  for (I = 0u; (I < Count) && (Nals != NULL); I++) {
    if ((HasSps == 0) && (Nals[I].Type == HPHE_NAL_SPS)) {
      *SpsIndex = I;
      HasSps = 1;
    } else if ((HasPps == 0) && (Nals[I].Type == HPHE_NAL_PPS)) {
      *PpsIndex = I;
      HasPps = 1;
    }
  }
  return ((HasSps != 0) && (HasPps != 0)) ? 1 : 0;
}

/* ---- 上右对角扫描次序 -------------------------------------------------------------------------------------------- */

/*
 * 6.5.3 的上右对角扫描（只做 4x4 与 8x8）：sPos 从小到大给 (X, Y)。按 (6-11) 的循环
 * 生成，不抄现成的表。X、Y 各要能放 BlkSize * BlkSize 个项。
 */
static inline void
HpheDiagScan (uint32_t BlkSize, uint8_t *X, uint8_t *Y)
{
  int      PX = 0;
  int      PY = 0;
  uint32_t I = 0u;
  uint32_t Total = BlkSize * BlkSize;

  while (1) {
    while (PY >= 0) {
      if ((PX < (int)BlkSize) && (PY < (int)BlkSize)) {
        if (I >= Total) {
          return;
        }
        X[I] = (uint8_t)PX;
        Y[I] = (uint8_t)PY;
        I++;
      }
      PY--;
      PX++;
    }
    PY = PX;
    PX = 0;
    if (I >= Total) {
      return;
    }
  }
}

/* ---- 缩放表 ------------------------------------------------------------------------------------------------------ */

/*
 * 缩放表。各表按下标 i（扫描位置，表 7-5、表 7-6 与 DXVA_Qmatrix_HEVC 的次序）存放；
 * Dc16x16、Dc32x32 是 16x16 与 32x32 的 DC 系数（式 7-47、7-49）。
 */
typedef struct {
  uint8_t List4x4[6][16];
  uint8_t List8x8[6][64];
  uint8_t List16x16[6][64];
  uint8_t List32x32[2][64];
  uint8_t Dc16x16[6];
  uint8_t Dc32x32[2];
} HPHE_SCALING;

/*
 * 表 7-6 的两组 64 个取值。取自 mesa 的 src/vulkan/runtime/vk_video.c 的
 * h265_scaling_list_default（Copyright © 2021 Red Hat，MIT 许可）：ScalingList8x8 与
 * ScalingList16x16 的 [0..2]（intra）、[3..5]（inter），ScalingList32x32 的 [0]、[1]。
 */
static const uint8_t HpheDefault8x8Intra[64] = {
  16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 17, 16, 17, 16, 17, 18,
  17, 18, 18, 17, 18, 21, 19, 20, 21, 20, 19, 21, 24, 22, 22, 24,
  24, 22, 22, 24, 25, 25, 27, 30, 27, 25, 25, 29, 31, 35, 35, 31,
  29, 36, 41, 44, 41, 36, 47, 54, 54, 47, 65, 70, 65, 88, 88, 115,
};

static const uint8_t HpheDefault8x8Inter[64] = {
  16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 17, 17, 17, 17, 17, 18,
  18, 18, 18, 18, 18, 20, 20, 20, 20, 20, 20, 20, 24, 24, 24, 24,
  24, 24, 24, 24, 25, 25, 25, 25, 25, 25, 25, 28, 28, 28, 28, 28,
  28, 33, 33, 33, 33, 33, 41, 41, 41, 41, 54, 54, 54, 71, 71, 91,
};

/* 缺省表：4x4 全 16（表 7-5）；8x8、16x16 的 0～2 用 intra、3～5 用 inter；32x32 的 0
   用 intra、1 用 inter；DC 全 16。 */
static inline void
HpheScalingDefault (HPHE_SCALING *S)
{
  uint32_t I;

  memset (S, 0, sizeof (*S));
  for (I = 0u; I < 6u; I++) {
    memset (S->List4x4[I], 16, sizeof (S->List4x4[I]));
    memcpy (S->List8x8[I], (I < 3u) ? HpheDefault8x8Intra : HpheDefault8x8Inter,
            sizeof (S->List8x8[I]));
    memcpy (S->List16x16[I], (I < 3u) ? HpheDefault8x8Intra : HpheDefault8x8Inter,
            sizeof (S->List16x16[I]));
  }
  memcpy (S->List32x32[0], HpheDefault8x8Intra, sizeof (S->List32x32[0]));
  memcpy (S->List32x32[1], HpheDefault8x8Inter, sizeof (S->List32x32[1]));
  memset (S->Dc16x16, 16, sizeof (S->Dc16x16));
  memset (S->Dc32x32, 16, sizeof (S->Dc32x32));
}

/* 取一张表的系数数组与 DC 项（sizeId 0、1 没有 DC 项）。32x32 只有 matrixId 0 与 3。 */
static inline void
HpheScalingEntry (HPHE_SCALING *S, uint32_t SizeId, uint32_t MatrixId, uint8_t **List,
                  uint8_t **Dc)
{
  switch (SizeId) {
  case 0u:
    *List = S->List4x4[MatrixId];
    *Dc   = NULL;
    break;
  case 1u:
    *List = S->List8x8[MatrixId];
    *Dc   = NULL;
    break;
  case 2u:
    *List = S->List16x16[MatrixId];
    *Dc   = &S->Dc16x16[MatrixId];
    break;
  default:
    *List = S->List32x32[MatrixId / 3u];
    *Dc   = &S->Dc32x32[MatrixId / 3u];
    break;
  }
}

/* 一张表的系数个数：4x4 为 16，其余为 Min(64, 1 << (4 + 2 * sizeId)) = 64。 */
static inline uint32_t
HpheScalingCoefCount (uint32_t SizeId)
{
  return (SizeId == 0u) ? 16u : 64u;
}

/*
 * scaling_list_data()（7.3.4）。先把全部项置为缺省表（表 7-5、7-6），再按语法覆盖：
 *   - scaling_list_pred_mode_flag 为 0 且 delta 为 0：沿用缺省表；
 *   - 为 0 且 delta 非 0：从 refMatrixId（式 7-42，32x32 的步长为 3）整张拷来，DC 一起拷；
 *   - 为 1：从 nextCoef = 8（sizeId > 1 时先是 DC 的取值）起按扫描位置逐个加 delta。
 * 取值超出规范（delta 越过可引用的矩阵、系数为 0、DC 或 delta 超出 7.4.3.2.1.2 的范围）时拒绝。
 */
static inline int
HpheScalingListData (HPHE_BITS *R, HPHE_SCALING *S, HPHE_ERR *Err)
{
  uint32_t SizeId;
  uint32_t MatrixId;
  uint32_t Step;
  uint32_t CoefNum;
  uint32_t I;

  HpheErrClear (Err);
  HpheScalingDefault (S);
  for (SizeId = 0u; SizeId < 4u; SizeId++) {
    Step = (SizeId == 3u) ? 3u : 1u;
    for (MatrixId = 0u; MatrixId < 6u; MatrixId += Step) {
      uint8_t  *List = NULL;
      uint8_t  *Dc = NULL;
      uint32_t PredMode;

      PredMode = HpheReadBits (R, "scaling_list_pred_mode_flag", 1);
      if (R->Err != HPHE_OK) {
        HpheErrSet (Err, R->Err, R->ErrField, R->ErrValue);
        return R->Err;
      }
      HpheScalingEntry (S, SizeId, MatrixId, &List, &Dc);
      CoefNum = HpheScalingCoefCount (SizeId);
      if (PredMode == 0u) {
        uint32_t Delta = HpheReadUe (R, "scaling_list_pred_matrix_id_delta");

        if (R->Err != HPHE_OK) {
          HpheErrSet (Err, R->Err, R->ErrField, R->ErrValue);
          return R->Err;
        }
        if (Delta > (MatrixId / Step)) {
          HpheBitsErr (R, HPHE_ERR_RANGE, "scaling_list_pred_matrix_id_delta", Delta);
          HpheErrSet (Err, R->Err, R->ErrField, R->ErrValue);
          return R->Err;
        }
        if (Delta != 0u) {
          uint32_t RefMatrixId = MatrixId - (Delta * Step);
          uint8_t *RefList = NULL;
          uint8_t *RefDc = NULL;

          HpheScalingEntry (S, SizeId, RefMatrixId, &RefList, &RefDc);
          memcpy (List, RefList, CoefNum);
          if ((Dc != NULL) && (RefDc != NULL)) {
            *Dc = *RefDc;
          }
        }
      } else {
        int32_t NextCoef = 8;
        int32_t DeltaCoef;

        if (SizeId > 1u) {
          DeltaCoef = HpheReadSe (R, "scaling_list_dc_coef_minus8");
          if (R->Err != HPHE_OK) {
            HpheErrSet (Err, R->Err, R->ErrField, R->ErrValue);
            return R->Err;
          }
          if ((DeltaCoef < -7) || (DeltaCoef > 247)) {
            HpheBitsErr (R, HPHE_ERR_RANGE, "scaling_list_dc_coef_minus8", (uint32_t)DeltaCoef);
            HpheErrSet (Err, R->Err, R->ErrField, R->ErrValue);
            return R->Err;
          }
          if (Dc != NULL) {
            *Dc = (uint8_t)(DeltaCoef + 8);
          }
          NextCoef = DeltaCoef + 8;
        }
        for (I = 0u; I < CoefNum; I++) {
          DeltaCoef = HpheReadSe (R, "scaling_list_delta_coef");
          if (R->Err != HPHE_OK) {
            HpheErrSet (Err, R->Err, R->ErrField, R->ErrValue);
            return R->Err;
          }
          if ((DeltaCoef < -128) || (DeltaCoef > 127)) {
            HpheBitsErr (R, HPHE_ERR_RANGE, "scaling_list_delta_coef", (uint32_t)DeltaCoef);
            HpheErrSet (Err, R->Err, R->ErrField, R->ErrValue);
            return R->Err;
          }
          NextCoef = (NextCoef + DeltaCoef + 256) % 256;
          if (NextCoef == 0) {
            HpheBitsErr (R, HPHE_ERR_SYNTAX, "ScalingList", 0u);
            HpheErrSet (Err, R->Err, R->ErrField, R->ErrValue);
            return R->Err;
          }
          List[I] = (uint8_t)NextCoef;
        }
      }
    }
  }
  return HPHE_OK;
}

/* ---- 短期参考集 -------------------------------------------------------------------------------------------------- */

/*
 * 一个候选短期参考集（7.4.8）：负、正两个方向的 DeltaPoc 与两个“用于本帧”标志，
 * 都在下标 0..NumNegative-1 / NumPositive-1。
 */
typedef struct {
  uint32_t NumNegative;
  uint32_t NumPositive;
  int32_t  DeltaPocS0[HPHE_MAX_RPS_PICS];
  int32_t  DeltaPocS1[HPHE_MAX_RPS_PICS];
  uint32_t UsedS0[HPHE_MAX_RPS_PICS];
  uint32_t UsedS1[HPHE_MAX_RPS_PICS];
} HPHE_RPS;

/* ---- 序列参数集 -------------------------------------------------------------------------------------------------- */

typedef struct {
  uint32_t VpsId;
  uint32_t MaxSubLayersMinus1;
  uint32_t TemporalIdNesting;
  uint32_t ProfileSpace;
  uint32_t TierFlag;
  uint32_t ProfileIdc;
  uint32_t LevelIdc;

  uint32_t SpsId;
  uint32_t ChromaFormatIdc;
  uint32_t SeparateColourPlaneFlag;
  uint32_t Width;   /* pic_width_in_luma_samples */
  uint32_t Height;
  uint32_t ConformanceWindowFlag;
  uint32_t ConfWinLeftOffset;
  uint32_t ConfWinRightOffset;
  uint32_t ConfWinTopOffset;
  uint32_t ConfWinBottomOffset;
  uint32_t BitDepthLumaMinus8;
  uint32_t BitDepthChromaMinus8;
  uint32_t Log2MaxPocLsbMinus4;
  uint32_t SubLayerOrderingInfoPresent;
  uint32_t MaxDecPicBufferingMinus1; /* 最高子层的取值 */
  uint32_t MaxNumReorderPics;        /* 最高子层的取值 */
  uint32_t MaxLatencyIncreasePlus1;  /* 最高子层的 sps_max_latency_increase_plus1（式 7-9 用） */
  uint32_t Log2MinLumaCbSizeMinus3;
  uint32_t Log2DiffMaxMinLumaCbSize;
  uint32_t Log2MinLumaTbSizeMinus2;
  uint32_t Log2DiffMaxMinLumaTbSize;
  uint32_t MaxTransformHierarchyDepthInter;
  uint32_t MaxTransformHierarchyDepthIntra;
  uint32_t ScalingListEnabled;
  uint32_t SpsScalingListPresent;
  HPHE_SCALING SpsScaling;
  uint32_t AmpEnabled;
  uint32_t SaoEnabled;
  uint32_t PcmEnabled;
  uint32_t PcmBitDepthLumaMinus1;
  uint32_t PcmBitDepthChromaMinus1;
  uint32_t Log2MinPcmCbSizeMinus3;
  uint32_t Log2DiffMaxMinPcmCbSize;
  uint32_t PcmLoopFilterDisabled;
  uint32_t NumShortTermRps;
  HPHE_RPS Rps[HPHE_MAX_RPS];
  uint32_t LongTermPicsPresent;
  uint32_t NumLongTermSps;
  uint32_t LtPocLsbSps[HPHE_MAX_LT_SPS];
  uint32_t LtUsedSps[HPHE_MAX_LT_SPS];
  uint32_t TemporalMvpEnabled;
  uint32_t StrongIntraSmoothing;
  uint32_t VuiPresent;
  uint32_t ExtensionPresent;
  uint32_t RangeExtensionFlag;
  uint32_t MultilayerExtensionFlag;
  uint32_t ThreeDExtensionFlag;
  uint32_t SccExtensionFlag;
  uint32_t Extension4Bits;
} HPHE_SPS;

/*
 * profile_tier_level(1, MaxSubLayersMinus1)（7.3.3）：留 general 的 profile、tier、
 * level 三个值，其余按固定位数走过。7.3.3 注明位数不受 profile 的条件影响：约束段在任何
 * profile 下都是 43 位加 1 位 inbld/reserved。
 */
static inline void
HpheReadProfileTierLevel (HPHE_BITS *R, uint32_t MaxSubLayersMinus1, HPHE_SPS *Sps)
{
  uint32_t SubProfile[HPHE_MAX_SUB_LAYERS];
  uint32_t SubLevel[HPHE_MAX_SUB_LAYERS];
  uint32_t I;

  Sps->ProfileSpace = HpheReadBits (R, "general_profile_space", 2);
  Sps->TierFlag = HpheReadBits (R, "general_tier_flag", 1);
  Sps->ProfileIdc = HpheReadBits (R, "general_profile_idc", 5);
  HpheSkipBits (R, "general_profile_compatibility_flag", 32u);
  HpheSkipBits (R, "general_source_flag", 4u);
  HpheSkipBits (R, "general_constraint_flag", 43u);
  HpheSkipBits (R, "general_inbld_flag", 1u);
  Sps->LevelIdc = HpheReadBits (R, "general_level_idc", 8);
  if (R->Err != HPHE_OK) {
    return;
  }
  for (I = 0u; I < MaxSubLayersMinus1; I++) {
    SubProfile[I] = HpheReadBits (R, "sub_layer_profile_present_flag", 1);
    SubLevel[I] = HpheReadBits (R, "sub_layer_level_present_flag", 1);
  }
  if (MaxSubLayersMinus1 > 0u) {
    HpheSkipBits (R, "reserved_zero_2bits", 2u * (8u - MaxSubLayersMinus1));
  }
  for (I = 0u; I < MaxSubLayersMinus1; I++) {
    if (SubProfile[I] != 0u) {
      HpheSkipBits (R, "sub_layer_profile", 88u);
    }
    if (SubLevel[I] != 0u) {
      HpheSkipBits (R, "sub_layer_level_idc", 8u);
    }
  }
}

/* sub_layer_hrd_parameters()：只为走过它，值不保存。Present 是该组（nal 或 vcl）的
   存在标志。 */
static inline void
HpheSkipSubLayerHrd (HPHE_BITS *R, uint32_t CpbCntMinus1, uint32_t Present, uint32_t SubPic)
{
  uint32_t I;

  if (Present == 0u) {
    return;
  }
  for (I = 0u; I <= CpbCntMinus1; I++) {
    (void)HpheReadUe (R, "bit_rate_value_minus1");
    (void)HpheReadUe (R, "cpb_size_value_minus1");
    if (SubPic != 0u) {
      (void)HpheReadUe (R, "cpb_size_du_value_minus1");
      (void)HpheReadUe (R, "bit_rate_du_value_minus1");
    }
    (void)HpheReadBits (R, "cbr_flag", 1);
  }
}

/* hrd_parameters(1, MaxSubLayersMinus1)：只为走过它，值不保存。 */
static inline void
HpheSkipHrd (HPHE_BITS *R, uint32_t MaxSubLayersMinus1)
{
  uint32_t CpbCnt[HPHE_MAX_SUB_LAYERS];
  uint32_t NalHrd;
  uint32_t VclHrd;
  uint32_t SubPic = 0u;
  uint32_t I;

  NalHrd = HpheReadBits (R, "nal_hrd_parameters_present_flag", 1);
  VclHrd = HpheReadBits (R, "vcl_hrd_parameters_present_flag", 1);
  if ((NalHrd != 0u) || (VclHrd != 0u)) {
    SubPic = HpheReadBits (R, "sub_pic_hrd_params_present_flag", 1);
    if (SubPic != 0u) {
      (void)HpheReadBits (R, "tick_divisor_minus2", 8);
      (void)HpheReadBits (R, "du_cpb_removal_delay_increment_length_minus1", 5);
      (void)HpheReadBits (R, "sub_pic_cpb_params_in_pic_timing_sei_flag", 1);
      (void)HpheReadBits (R, "dpb_output_delay_du_length_minus1", 5);
    }
    (void)HpheReadBits (R, "bit_rate_scale", 4);
    (void)HpheReadBits (R, "cpb_size_scale", 4);
    if (SubPic != 0u) {
      (void)HpheReadBits (R, "cpb_size_du_scale", 4);
    }
    (void)HpheReadBits (R, "initial_cpb_removal_delay_length_minus1", 5);
    (void)HpheReadBits (R, "au_cpb_removal_delay_length_minus1", 5);
    (void)HpheReadBits (R, "dpb_output_delay_length_minus1", 5);
  }
  for (I = 0u; (I <= MaxSubLayersMinus1) && (I < HPHE_MAX_SUB_LAYERS); I++) {
    uint32_t FixedGeneral;
    uint32_t FixedWithin;
    uint32_t LowDelay = 0u;

    FixedGeneral = HpheReadBits (R, "fixed_pic_rate_general_flag", 1);
    FixedWithin = (FixedGeneral != 0u)
        ? 1u : HpheReadBits (R, "fixed_pic_rate_within_cvs_flag", 1);
    if (FixedWithin != 0u) {
      (void)HpheReadUe (R, "elemental_duration_in_tc_minus1");
    } else {
      LowDelay = HpheReadBits (R, "low_delay_hrd_flag", 1);
    }
    CpbCnt[I] = 0u;
    if (LowDelay == 0u) {
      CpbCnt[I] = HpheReadUe (R, "cpb_cnt_minus1");
      if (CpbCnt[I] > 31u) {
        HpheBitsErr (R, HPHE_ERR_RANGE, "cpb_cnt_minus1", CpbCnt[I]);
        return;
      }
    }
    HpheSkipSubLayerHrd (R, CpbCnt[I], NalHrd, SubPic);
    HpheSkipSubLayerHrd (R, CpbCnt[I], VclHrd, SubPic);
  }
}

/* vui_parameters()（附录 E.2.1）：只为走过它，值不保存。 */
static inline void
HpheSkipVui (HPHE_BITS *R, uint32_t MaxSubLayersMinus1)
{
  uint32_t Flag;
  uint32_t Idc;

  Flag = HpheReadBits (R, "aspect_ratio_info_present_flag", 1);
  if (Flag != 0u) {
    Idc = HpheReadBits (R, "aspect_ratio_idc", 8);
    if (Idc == 255u) {
      (void)HpheReadBits (R, "sar_width", 16);
      (void)HpheReadBits (R, "sar_height", 16);
    }
  }
  Flag = HpheReadBits (R, "overscan_info_present_flag", 1);
  if (Flag != 0u) {
    (void)HpheReadBits (R, "overscan_appropriate_flag", 1);
  }
  Flag = HpheReadBits (R, "video_signal_type_present_flag", 1);
  if (Flag != 0u) {
    (void)HpheReadBits (R, "video_format", 3);
    (void)HpheReadBits (R, "video_full_range_flag", 1);
    Flag = HpheReadBits (R, "colour_description_present_flag", 1);
    if (Flag != 0u) {
      (void)HpheReadBits (R, "colour_primaries", 8);
      (void)HpheReadBits (R, "transfer_characteristics", 8);
      (void)HpheReadBits (R, "matrix_coeffs", 8);
    }
  }
  Flag = HpheReadBits (R, "chroma_loc_info_present_flag", 1);
  if (Flag != 0u) {
    (void)HpheReadUe (R, "chroma_sample_loc_type_top_field");
    (void)HpheReadUe (R, "chroma_sample_loc_type_bottom_field");
  }
  (void)HpheReadBits (R, "neutral_chroma_indication_flag", 1);
  (void)HpheReadBits (R, "field_seq_flag", 1);
  (void)HpheReadBits (R, "frame_field_info_present_flag", 1);
  Flag = HpheReadBits (R, "default_display_window_flag", 1);
  if (Flag != 0u) {
    (void)HpheReadUe (R, "def_disp_win_left_offset");
    (void)HpheReadUe (R, "def_disp_win_right_offset");
    (void)HpheReadUe (R, "def_disp_win_top_offset");
    (void)HpheReadUe (R, "def_disp_win_bottom_offset");
  }
  Flag = HpheReadBits (R, "vui_timing_info_present_flag", 1);
  if (Flag != 0u) {
    (void)HpheReadBits (R, "vui_num_units_in_tick", 32);
    (void)HpheReadBits (R, "vui_time_scale", 32);
    Flag = HpheReadBits (R, "vui_poc_proportional_to_timing_flag", 1);
    if (Flag != 0u) {
      (void)HpheReadUe (R, "vui_num_ticks_poc_diff_one_minus1");
    }
    Flag = HpheReadBits (R, "vui_hrd_parameters_present_flag", 1);
    if (Flag != 0u) {
      HpheSkipHrd (R, MaxSubLayersMinus1);
    }
  }
  Flag = HpheReadBits (R, "bitstream_restriction_flag", 1);
  if (Flag != 0u) {
    (void)HpheReadBits (R, "tiles_fixed_structure_flag", 1);
    (void)HpheReadBits (R, "motion_vectors_over_pic_boundaries_flag", 1);
    (void)HpheReadBits (R, "restricted_ref_pic_lists_flag", 1);
    (void)HpheReadUe (R, "min_spatial_segmentation_idc");
    (void)HpheReadUe (R, "max_bytes_per_pic_denom");
    (void)HpheReadUe (R, "max_bits_per_min_cu_denom");
    (void)HpheReadUe (R, "log2_max_mv_length_horizontal");
    (void)HpheReadUe (R, "log2_max_mv_length_vertical");
  }
}

/*
 * 7.4.8 的帧间预测：由参考集合 Ref、deltaRps 与 j = 0..NumDeltaPocs 的 Used/UseDelta
 * 两组标志推出 Out。两组标志各要有 Ref 的负数项与正数项之和再加一项。
 */
static inline int
HpheStRpsPredicted (const HPHE_RPS *Ref, int32_t DeltaRps, const uint32_t *Used,
                    const uint32_t *UseDelta, HPHE_RPS *Out, HPHE_ERR *Err)
{
  uint32_t NumDelta = Ref->NumNegative + Ref->NumPositive;
  uint32_t J;
  uint32_t Index;
  uint32_t Count;
  int32_t  Dpoc;

  HpheErrClear (Err);
  /* (7-61)：S0 从参考集合的 S1（倒序）、deltaRps 本身、参考集合的 S0（顺序）取。 */
  Count = 0u;
  for (J = Ref->NumPositive; J > 0u; J--) {
    uint32_t S1Index = J - 1u;

    Dpoc = Ref->DeltaPocS1[S1Index] + DeltaRps;
    Index = Ref->NumNegative + S1Index;
    if ((Dpoc < 0) && (UseDelta[Index] != 0u)) {
      if (Count >= HPHE_MAX_RPS_PICS) {
        HpheErrSet (Err, HPHE_ERR_RANGE, "NumNegativePics", Count + 1u);
        return HPHE_ERR_RANGE;
      }
      Out->DeltaPocS0[Count] = Dpoc;
      Out->UsedS0[Count] = Used[Index];
      Count++;
    }
  }
  if ((DeltaRps < 0) && (UseDelta[NumDelta] != 0u)) {
    if (Count >= HPHE_MAX_RPS_PICS) {
      HpheErrSet (Err, HPHE_ERR_RANGE, "NumNegativePics", Count + 1u);
      return HPHE_ERR_RANGE;
    }
    Out->DeltaPocS0[Count] = DeltaRps;
    Out->UsedS0[Count] = Used[NumDelta];
    Count++;
  }
  for (J = 0u; J < Ref->NumNegative; J++) {
    Dpoc = Ref->DeltaPocS0[J] + DeltaRps;
    if ((Dpoc < 0) && (UseDelta[J] != 0u)) {
      if (Count >= HPHE_MAX_RPS_PICS) {
        HpheErrSet (Err, HPHE_ERR_RANGE, "NumNegativePics", Count + 1u);
        return HPHE_ERR_RANGE;
      }
      Out->DeltaPocS0[Count] = Dpoc;
      Out->UsedS0[Count] = Used[J];
      Count++;
    }
  }
  Out->NumNegative = Count;
  /* (7-62)：S1 从参考集合的 S0（倒序）、deltaRps 本身、参考集合的 S1（顺序）取。 */
  Count = 0u;
  for (J = Ref->NumNegative; J > 0u; J--) {
    uint32_t S0Index = J - 1u;

    Dpoc = Ref->DeltaPocS0[S0Index] + DeltaRps;
    if ((Dpoc > 0) && (UseDelta[S0Index] != 0u)) {
      if (Count >= HPHE_MAX_RPS_PICS) {
        HpheErrSet (Err, HPHE_ERR_RANGE, "NumPositivePics", Count + 1u);
        return HPHE_ERR_RANGE;
      }
      Out->DeltaPocS1[Count] = Dpoc;
      Out->UsedS1[Count] = Used[S0Index];
      Count++;
    }
  }
  if ((DeltaRps > 0) && (UseDelta[NumDelta] != 0u)) {
    if (Count >= HPHE_MAX_RPS_PICS) {
      HpheErrSet (Err, HPHE_ERR_RANGE, "NumPositivePics", Count + 1u);
      return HPHE_ERR_RANGE;
    }
    Out->DeltaPocS1[Count] = DeltaRps;
    Out->UsedS1[Count] = Used[NumDelta];
    Count++;
  }
  for (J = 0u; J < Ref->NumPositive; J++) {
    Dpoc = Ref->DeltaPocS1[J] + DeltaRps;
    Index = Ref->NumNegative + J;
    if ((Dpoc > 0) && (UseDelta[Index] != 0u)) {
      if (Count >= HPHE_MAX_RPS_PICS) {
        HpheErrSet (Err, HPHE_ERR_RANGE, "NumPositivePics", Count + 1u);
        return HPHE_ERR_RANGE;
      }
      Out->DeltaPocS1[Count] = Dpoc;
      Out->UsedS1[Count] = Used[Index];
      Count++;
    }
  }
  Out->NumPositive = Count;
  return HPHE_OK;
}

/*
 * st_ref_pic_set(StRpsIdx)（7.3.7）与它的推导（7.4.8）。直接写出的集合按 (7-63)～
 * (7-70) 取值；帧间预测的集合按 (7-59)～(7-62) 从 RefRpsIdx = StRpsIdx - 1（SPS 里
 * delta_idx_minus1 不出现，推断为 0）推出两个方向的 DeltaPoc 与标志。
 */
static inline void
HpheReadStRps (HPHE_BITS *R, uint32_t StRpsIdx, HPHE_SPS *Sps)
{
  HPHE_RPS *Out = &Sps->Rps[StRpsIdx];
  uint32_t Pred = 0u;

  if (StRpsIdx != 0u) {
    Pred = HpheReadBits (R, "inter_ref_pic_set_prediction_flag", 1);
    if (R->Err != HPHE_OK) {
      return;
    }
  }
  if (Pred == 0u) {
    uint32_t NumNeg = HpheReadUe (R, "num_negative_pics");
    uint32_t NumPos = HpheReadUe (R, "num_positive_pics");
    uint32_t I;

    if (R->Err != HPHE_OK) {
      return;
    }
    if ((NumNeg > HPHE_MAX_RPS_PICS) || (NumPos > HPHE_MAX_RPS_PICS) ||
        ((NumNeg + NumPos) > HPHE_MAX_RPS_PICS)) {
      HpheBitsErr (R, HPHE_ERR_RANGE, "num_negative_pics + num_positive_pics", NumNeg + NumPos);
      return;
    }
    Out->NumNegative = NumNeg;
    Out->NumPositive = NumPos;
    for (I = 0u; I < NumNeg; I++) {
      uint32_t Minus1 = HpheReadUe (R, "delta_poc_s0_minus1");
      uint32_t Used = HpheReadBits (R, "used_by_curr_pic_s0_flag", 1);

      if (R->Err != HPHE_OK) {
        return;
      }
      if (Minus1 > 0x7FFFu) {
        HpheBitsErr (R, HPHE_ERR_RANGE, "delta_poc_s0_minus1", Minus1);
        return;
      }
      Out->DeltaPocS0[I] = ((I == 0u) ? 0 : Out->DeltaPocS0[I - 1u]) - (int32_t)(Minus1 + 1u);
      Out->UsedS0[I] = Used;
    }
    for (I = 0u; I < NumPos; I++) {
      uint32_t Minus1 = HpheReadUe (R, "delta_poc_s1_minus1");
      uint32_t Used = HpheReadBits (R, "used_by_curr_pic_s1_flag", 1);

      if (R->Err != HPHE_OK) {
        return;
      }
      if (Minus1 > 0x7FFFu) {
        HpheBitsErr (R, HPHE_ERR_RANGE, "delta_poc_s1_minus1", Minus1);
        return;
      }
      Out->DeltaPocS1[I] = ((I == 0u) ? 0 : Out->DeltaPocS1[I - 1u]) + (int32_t)(Minus1 + 1u);
      Out->UsedS1[I] = Used;
    }
    return;
  }

  {
    const HPHE_RPS *Ref = &Sps->Rps[StRpsIdx - 1u];
    uint32_t Used[HPHE_MAX_RPS_PICS + 1u];
    uint32_t UseDelta[HPHE_MAX_RPS_PICS + 1u];
    uint32_t NumDelta = Ref->NumNegative + Ref->NumPositive;
    uint32_t Sign;
    uint32_t AbsMinus1;
    int32_t  DeltaRps;
    uint32_t J;
    HPHE_ERR E;
    int      Rc;

    Sign = HpheReadBits (R, "delta_rps_sign", 1);
    AbsMinus1 = HpheReadUe (R, "abs_delta_rps_minus1");
    if (R->Err != HPHE_OK) {
      return;
    }
    if (AbsMinus1 > 0x7FFFu) {
      HpheBitsErr (R, HPHE_ERR_RANGE, "abs_delta_rps_minus1", AbsMinus1);
      return;
    }
    if (NumDelta > HPHE_MAX_RPS_PICS) {
      HpheBitsErr (R, HPHE_ERR_RANGE, "NumDeltaPocs", NumDelta);
      return;
    }
    DeltaRps = ((Sign != 0u) ? -1 : 1) * (int32_t)(AbsMinus1 + 1u);
    for (J = 0u; J <= NumDelta; J++) {
      Used[J] = HpheReadBits (R, "used_by_curr_pic_flag", 1);
      if (R->Err != HPHE_OK) {
        return;
      }
      UseDelta[J] = Used[J];
      if (Used[J] == 0u) {
        UseDelta[J] = HpheReadBits (R, "use_delta_flag", 1);
      }
    }
    Rc = HpheStRpsPredicted (Ref, DeltaRps, Used, UseDelta, Out, &E);
    if (Rc != HPHE_OK) {
      HpheBitsErr (R, Rc, E.Field, E.Value);
    }
  }
}

/*
 * seq_parameter_set_rbsp() 的数据部分（7.3.2.2.1）。Data 是去掉防竞争字节、从第一个
 * 语法元素起的 RBSP。VUI 与扩展只走语法，扩展里任何一个标志为 1 时按不支持拒绝。
 */
static inline int
HpheSpsParse (const uint8_t *Data, size_t Bytes, HPHE_SPS *Sps, HPHE_ERR *Err)
{
  HPHE_BITS R;
  uint32_t I;
  uint32_t First;
  uint32_t MaxDec = 0u;

  memset (Sps, 0, sizeof (*Sps));
  HpheErrClear (Err);
  HpheBitsInit (&R, Data, Bytes);

  Sps->VpsId = HpheReadBits (&R, "sps_video_parameter_set_id", 4);
  Sps->MaxSubLayersMinus1 = HpheReadBits (&R, "sps_max_sub_layers_minus1", 3);
  Sps->TemporalIdNesting = HpheReadBits (&R, "sps_temporal_id_nesting_flag", 1);
  if ((R.Err == HPHE_OK) && (Sps->MaxSubLayersMinus1 > 6u)) {
    HpheBitsErr (&R, HPHE_ERR_RANGE, "sps_max_sub_layers_minus1", Sps->MaxSubLayersMinus1);
  }
  HpheReadProfileTierLevel (&R, Sps->MaxSubLayersMinus1, Sps);
  Sps->SpsId = HpheReadUe (&R, "sps_seq_parameter_set_id");
  if ((R.Err == HPHE_OK) && (Sps->SpsId > 15u)) {
    HpheBitsErr (&R, HPHE_ERR_RANGE, "sps_seq_parameter_set_id", Sps->SpsId);
  }
  Sps->ChromaFormatIdc = HpheReadUe (&R, "chroma_format_idc");
  if ((R.Err == HPHE_OK) && (Sps->ChromaFormatIdc > 3u)) {
    HpheBitsErr (&R, HPHE_ERR_RANGE, "chroma_format_idc", Sps->ChromaFormatIdc);
  }
  if (Sps->ChromaFormatIdc == 3u) {
    Sps->SeparateColourPlaneFlag = HpheReadBits (&R, "separate_colour_plane_flag", 1);
  }
  Sps->Width = HpheReadUe (&R, "pic_width_in_luma_samples");
  Sps->Height = HpheReadUe (&R, "pic_height_in_luma_samples");
  if (R.Err != HPHE_OK) {
    HpheErrSet (Err, R.Err, R.ErrField, R.ErrValue);
    return R.Err;
  }
  if (Sps->Width == 0u) {
    HpheBitsErr (&R, HPHE_ERR_SYNTAX, "pic_width_in_luma_samples", Sps->Width);
  }
  if (Sps->Height == 0u) {
    HpheBitsErr (&R, HPHE_ERR_SYNTAX, "pic_height_in_luma_samples", Sps->Height);
  }
  Sps->ConformanceWindowFlag = HpheReadBits (&R, "conformance_window_flag", 1);
  if (Sps->ConformanceWindowFlag != 0u) {
    Sps->ConfWinLeftOffset = HpheReadUe (&R, "conf_win_left_offset");
    Sps->ConfWinRightOffset = HpheReadUe (&R, "conf_win_right_offset");
    Sps->ConfWinTopOffset = HpheReadUe (&R, "conf_win_top_offset");
    Sps->ConfWinBottomOffset = HpheReadUe (&R, "conf_win_bottom_offset");
  }
  Sps->BitDepthLumaMinus8 = HpheReadUe (&R, "bit_depth_luma_minus8");
  Sps->BitDepthChromaMinus8 = HpheReadUe (&R, "bit_depth_chroma_minus8");
  Sps->Log2MaxPocLsbMinus4 = HpheReadUe (&R, "log2_max_pic_order_cnt_lsb_minus4");
  if (R.Err != HPHE_OK) {
    HpheErrSet (Err, R.Err, R.ErrField, R.ErrValue);
    return R.Err;
  }
  if (Sps->BitDepthLumaMinus8 > 8u) {
    HpheBitsErr (&R, HPHE_ERR_RANGE, "bit_depth_luma_minus8", Sps->BitDepthLumaMinus8);
  }
  if (Sps->BitDepthChromaMinus8 > 8u) {
    HpheBitsErr (&R, HPHE_ERR_RANGE, "bit_depth_chroma_minus8", Sps->BitDepthChromaMinus8);
  }
  if (Sps->Log2MaxPocLsbMinus4 > 12u) {
    HpheBitsErr (&R, HPHE_ERR_RANGE, "log2_max_pic_order_cnt_lsb_minus4",
                 Sps->Log2MaxPocLsbMinus4);
  }
  Sps->SubLayerOrderingInfoPresent = HpheReadBits (&R, "sps_sub_layer_ordering_info_present_flag", 1);
  First = (Sps->SubLayerOrderingInfoPresent != 0u) ? 0u : Sps->MaxSubLayersMinus1;
  for (I = First; (I <= Sps->MaxSubLayersMinus1) && (I < HPHE_MAX_SUB_LAYERS); I++) {
    MaxDec = HpheReadUe (&R, "sps_max_dec_pic_buffering_minus1");
    Sps->MaxNumReorderPics = HpheReadUe (&R, "sps_max_num_reorder_pics");
    Sps->MaxLatencyIncreasePlus1 = HpheReadUe (&R, "sps_max_latency_increase_plus1");
  }
  Sps->MaxDecPicBufferingMinus1 = MaxDec;
  if ((R.Err == HPHE_OK) && (MaxDec > 15u)) {
    HpheBitsErr (&R, HPHE_ERR_RANGE, "sps_max_dec_pic_buffering_minus1", MaxDec);
  }
  Sps->Log2MinLumaCbSizeMinus3 = HpheReadUe (&R, "log2_min_luma_coding_block_size_minus3");
  Sps->Log2DiffMaxMinLumaCbSize = HpheReadUe (&R, "log2_diff_max_min_luma_coding_block_size");
  Sps->Log2MinLumaTbSizeMinus2 = HpheReadUe (&R, "log2_min_luma_transform_block_size_minus2");
  Sps->Log2DiffMaxMinLumaTbSize = HpheReadUe (&R, "log2_diff_max_min_luma_transform_block_size");
  Sps->MaxTransformHierarchyDepthInter = HpheReadUe (&R, "max_transform_hierarchy_depth_inter");
  Sps->MaxTransformHierarchyDepthIntra = HpheReadUe (&R, "max_transform_hierarchy_depth_intra");
  Sps->ScalingListEnabled = HpheReadBits (&R, "scaling_list_enabled_flag", 1);
  if (Sps->ScalingListEnabled != 0u) {
    Sps->SpsScalingListPresent = HpheReadBits (&R, "sps_scaling_list_data_present_flag", 1);
    if (Sps->SpsScalingListPresent != 0u) {
      int SclRc = HpheScalingListData (&R, &Sps->SpsScaling, Err);

      if (SclRc != HPHE_OK) {
        return SclRc;
      }
    }
  }
  Sps->AmpEnabled = HpheReadBits (&R, "amp_enabled_flag", 1);
  Sps->SaoEnabled = HpheReadBits (&R, "sample_adaptive_offset_enabled_flag", 1);
  Sps->PcmEnabled = HpheReadBits (&R, "pcm_enabled_flag", 1);
  if (Sps->PcmEnabled != 0u) {
    Sps->PcmBitDepthLumaMinus1 = HpheReadBits (&R, "pcm_sample_bit_depth_luma_minus1", 4);
    Sps->PcmBitDepthChromaMinus1 = HpheReadBits (&R, "pcm_sample_bit_depth_chroma_minus1", 4);
    Sps->Log2MinPcmCbSizeMinus3 = HpheReadUe (&R, "log2_min_pcm_luma_coding_block_size_minus3");
    Sps->Log2DiffMaxMinPcmCbSize = HpheReadUe (&R, "log2_diff_max_min_pcm_luma_coding_block_size");
    Sps->PcmLoopFilterDisabled = HpheReadBits (&R, "pcm_loop_filter_disabled_flag", 1);
  }
  Sps->NumShortTermRps = HpheReadUe (&R, "num_short_term_ref_pic_sets");
  if (R.Err != HPHE_OK) {
    HpheErrSet (Err, R.Err, R.ErrField, R.ErrValue);
    return R.Err;
  }
  if (Sps->NumShortTermRps > HPHE_MAX_RPS) {
    HpheBitsErr (&R, HPHE_ERR_RANGE, "num_short_term_ref_pic_sets", Sps->NumShortTermRps);
    HpheErrSet (Err, R.Err, R.ErrField, R.ErrValue);
    return R.Err;
  }
  for (I = 0u; (I < Sps->NumShortTermRps) && (R.Err == HPHE_OK); I++) {
    HpheReadStRps (&R, I, Sps);
  }
  Sps->LongTermPicsPresent = HpheReadBits (&R, "long_term_ref_pics_present_flag", 1);
  if (Sps->LongTermPicsPresent != 0u) {
    Sps->NumLongTermSps = HpheReadUe (&R, "num_long_term_ref_pics_sps");
    if ((R.Err == HPHE_OK) && (Sps->NumLongTermSps > HPHE_MAX_LT_SPS)) {
      HpheBitsErr (&R, HPHE_ERR_RANGE, "num_long_term_ref_pics_sps", Sps->NumLongTermSps);
    }
    for (I = 0u; (I < Sps->NumLongTermSps) && (I < HPHE_MAX_LT_SPS); I++) {
      Sps->LtPocLsbSps[I] = HpheReadBits (&R, "lt_ref_pic_poc_lsb_sps",
                                          Sps->Log2MaxPocLsbMinus4 + 4u);
      Sps->LtUsedSps[I] = HpheReadBits (&R, "used_by_curr_pic_lt_sps_flag", 1);
    }
  }
  Sps->TemporalMvpEnabled = HpheReadBits (&R, "sps_temporal_mvp_enabled_flag", 1);
  Sps->StrongIntraSmoothing = HpheReadBits (&R, "strong_intra_smoothing_enabled_flag", 1);
  Sps->VuiPresent = HpheReadBits (&R, "vui_parameters_present_flag", 1);
  if (Sps->VuiPresent != 0u) {
    HpheSkipVui (&R, Sps->MaxSubLayersMinus1);
  }
  Sps->ExtensionPresent = HpheReadBits (&R, "sps_extension_present_flag", 1);
  if (Sps->ExtensionPresent != 0u) {
    Sps->RangeExtensionFlag = HpheReadBits (&R, "sps_range_extension_flag", 1);
    Sps->MultilayerExtensionFlag = HpheReadBits (&R, "sps_multilayer_extension_flag", 1);
    Sps->ThreeDExtensionFlag = HpheReadBits (&R, "sps_3d_extension_flag", 1);
    Sps->SccExtensionFlag = HpheReadBits (&R, "sps_scc_extension_flag", 1);
    Sps->Extension4Bits = HpheReadBits (&R, "sps_extension_4bits", 4);
  }
  if (R.Err != HPHE_OK) {
    HpheErrSet (Err, R.Err, R.ErrField, R.ErrValue);
    return R.Err;
  }
  if (Sps->RangeExtensionFlag != 0u) {
    HpheErrSet (Err, HPHE_ERR_UNSUPPORTED, "sps_range_extension_flag", 1u);
    return HPHE_ERR_UNSUPPORTED;
  }
  if (Sps->MultilayerExtensionFlag != 0u) {
    HpheErrSet (Err, HPHE_ERR_UNSUPPORTED, "sps_multilayer_extension_flag", 1u);
    return HPHE_ERR_UNSUPPORTED;
  }
  if (Sps->ThreeDExtensionFlag != 0u) {
    HpheErrSet (Err, HPHE_ERR_UNSUPPORTED, "sps_3d_extension_flag", 1u);
    return HPHE_ERR_UNSUPPORTED;
  }
  if (Sps->SccExtensionFlag != 0u) {
    HpheErrSet (Err, HPHE_ERR_UNSUPPORTED, "sps_scc_extension_flag", 1u);
    return HPHE_ERR_UNSUPPORTED;
  }
  return HPHE_OK;
}

/* ---- 图像参数集 -------------------------------------------------------------------------------------------------- */

typedef struct {
  uint32_t PpsId;
  uint32_t SpsId;
  uint32_t DependentSliceSegmentsEnabled;
  uint32_t OutputFlagPresent;
  uint32_t NumExtraSliceHeaderBits;
  uint32_t SignDataHidingEnabled;
  uint32_t CabacInitPresent;
  uint32_t NumRefIdxL0DefaultActiveMinus1;
  uint32_t NumRefIdxL1DefaultActiveMinus1;
  int32_t  InitQpMinus26;
  uint32_t ConstrainedIntraPred;
  uint32_t TransformSkipEnabled;
  uint32_t CuQpDeltaEnabled;
  uint32_t DiffCuQpDeltaDepth;
  int32_t  CbQpOffset;
  int32_t  CrQpOffset;
  uint32_t SliceChromaQpOffsetsPresent;
  uint32_t WeightedPred;
  uint32_t WeightedBipred;
  uint32_t TransquantBypassEnabled;
  uint32_t TilesEnabled;
  uint32_t EntropyCodingSyncEnabled; /* WPP */
  uint32_t NumTileColumnsMinus1;
  uint32_t NumTileRowsMinus1;
  uint32_t UniformSpacing;
  uint32_t ColumnWidthMinus1[HPHE_MAX_TILE_COLS - 1u];
  uint32_t RowHeightMinus1[HPHE_MAX_TILE_ROWS - 1u];
  uint32_t LoopFilterAcrossTilesEnabled;
  uint32_t LoopFilterAcrossSlicesEnabled;
  uint32_t DeblockingFilterControlPresent;
  uint32_t DeblockingFilterOverrideEnabled;
  uint32_t DeblockingFilterDisabled;
  int32_t  BetaOffsetDiv2;
  int32_t  TcOffsetDiv2;
  uint32_t PpsScalingListPresent;
  HPHE_SCALING PpsScaling;
  uint32_t ListsModificationPresent;
  uint32_t Log2ParallelMergeLevelMinus2;
  uint32_t SliceSegmentHeaderExtensionPresent;
  uint32_t ExtensionPresent;
  uint32_t RangeExtensionFlag;
  uint32_t MultilayerExtensionFlag;
  uint32_t ThreeDExtensionFlag;
  uint32_t SccExtensionFlag;
  uint32_t Extension4Bits;
} HPHE_PPS;

/*
 * pic_parameter_set_rbsp() 的数据部分（7.3.2.3.1）。tile 的列数与行数按 7.4.3.3.3 的
 * 上限（20 与 22）；scaling_list_data 与 SPS 的同一份语法。扩展里任何一个标志为 1 时
 * 按不支持拒绝。
 */
static inline int
HphePpsParse (const uint8_t *Data, size_t Bytes, HPHE_PPS *Pps, HPHE_ERR *Err)
{
  HPHE_BITS R;
  uint32_t I;

  memset (Pps, 0, sizeof (*Pps));
  HpheErrClear (Err);
  HpheBitsInit (&R, Data, Bytes);

  Pps->PpsId = HpheReadUe (&R, "pps_pic_parameter_set_id");
  Pps->SpsId = HpheReadUe (&R, "pps_seq_parameter_set_id");
  if (R.Err != HPHE_OK) {
    HpheErrSet (Err, R.Err, R.ErrField, R.ErrValue);
    return R.Err;
  }
  if (Pps->PpsId > 63u) {
    HpheBitsErr (&R, HPHE_ERR_RANGE, "pps_pic_parameter_set_id", Pps->PpsId);
  }
  if (Pps->SpsId > 15u) {
    HpheBitsErr (&R, HPHE_ERR_RANGE, "pps_seq_parameter_set_id", Pps->SpsId);
  }
  Pps->DependentSliceSegmentsEnabled = HpheReadBits (&R, "dependent_slice_segments_enabled_flag", 1);
  Pps->OutputFlagPresent = HpheReadBits (&R, "output_flag_present_flag", 1);
  Pps->NumExtraSliceHeaderBits = HpheReadBits (&R, "num_extra_slice_header_bits", 3);
  Pps->SignDataHidingEnabled = HpheReadBits (&R, "sign_data_hiding_enabled_flag", 1);
  Pps->CabacInitPresent = HpheReadBits (&R, "cabac_init_present_flag", 1);
  Pps->NumRefIdxL0DefaultActiveMinus1 = HpheReadUe (&R, "num_ref_idx_l0_default_active_minus1");
  Pps->NumRefIdxL1DefaultActiveMinus1 = HpheReadUe (&R, "num_ref_idx_l1_default_active_minus1");
  if (R.Err != HPHE_OK) {
    HpheErrSet (Err, R.Err, R.ErrField, R.ErrValue);
    return R.Err;
  }
  if (Pps->NumRefIdxL0DefaultActiveMinus1 > 14u) {
    HpheBitsErr (&R, HPHE_ERR_RANGE, "num_ref_idx_l0_default_active_minus1",
                 Pps->NumRefIdxL0DefaultActiveMinus1);
  }
  if (Pps->NumRefIdxL1DefaultActiveMinus1 > 14u) {
    HpheBitsErr (&R, HPHE_ERR_RANGE, "num_ref_idx_l1_default_active_minus1",
                 Pps->NumRefIdxL1DefaultActiveMinus1);
  }
  Pps->InitQpMinus26 = HpheReadSe (&R, "init_qp_minus26");
  Pps->ConstrainedIntraPred = HpheReadBits (&R, "constrained_intra_pred_flag", 1);
  Pps->TransformSkipEnabled = HpheReadBits (&R, "transform_skip_enabled_flag", 1);
  Pps->CuQpDeltaEnabled = HpheReadBits (&R, "cu_qp_delta_enabled_flag", 1);
  if (Pps->CuQpDeltaEnabled != 0u) {
    Pps->DiffCuQpDeltaDepth = HpheReadUe (&R, "diff_cu_qp_delta_depth");
  }
  Pps->CbQpOffset = HpheReadSe (&R, "pps_cb_qp_offset");
  Pps->CrQpOffset = HpheReadSe (&R, "pps_cr_qp_offset");
  Pps->SliceChromaQpOffsetsPresent = HpheReadBits (&R, "pps_slice_chroma_qp_offsets_present_flag", 1);
  if (R.Err != HPHE_OK) {
    HpheErrSet (Err, R.Err, R.ErrField, R.ErrValue);
    return R.Err;
  }
  if ((Pps->CbQpOffset < -12) || (Pps->CbQpOffset > 12)) {
    HpheBitsErr (&R, HPHE_ERR_RANGE, "pps_cb_qp_offset", (uint32_t)Pps->CbQpOffset);
  }
  if ((Pps->CrQpOffset < -12) || (Pps->CrQpOffset > 12)) {
    HpheBitsErr (&R, HPHE_ERR_RANGE, "pps_cr_qp_offset", (uint32_t)Pps->CrQpOffset);
  }
  Pps->WeightedPred = HpheReadBits (&R, "weighted_pred_flag", 1);
  Pps->WeightedBipred = HpheReadBits (&R, "weighted_bipred_flag", 1);
  Pps->TransquantBypassEnabled = HpheReadBits (&R, "transquant_bypass_enabled_flag", 1);
  Pps->TilesEnabled = HpheReadBits (&R, "tiles_enabled_flag", 1);
  Pps->EntropyCodingSyncEnabled = HpheReadBits (&R, "entropy_coding_sync_enabled_flag", 1);
  if (Pps->TilesEnabled != 0u) {
    Pps->NumTileColumnsMinus1 = HpheReadUe (&R, "num_tile_columns_minus1");
    Pps->NumTileRowsMinus1 = HpheReadUe (&R, "num_tile_rows_minus1");
    if (R.Err != HPHE_OK) {
      HpheErrSet (Err, R.Err, R.ErrField, R.ErrValue);
      return R.Err;
    }
    if (Pps->NumTileColumnsMinus1 >= HPHE_MAX_TILE_COLS) {
      HpheBitsErr (&R, HPHE_ERR_RANGE, "num_tile_columns_minus1", Pps->NumTileColumnsMinus1);
      HpheErrSet (Err, R.Err, R.ErrField, R.ErrValue);
      return R.Err;
    }
    if (Pps->NumTileRowsMinus1 >= HPHE_MAX_TILE_ROWS) {
      HpheBitsErr (&R, HPHE_ERR_RANGE, "num_tile_rows_minus1", Pps->NumTileRowsMinus1);
      HpheErrSet (Err, R.Err, R.ErrField, R.ErrValue);
      return R.Err;
    }
    Pps->UniformSpacing = HpheReadBits (&R, "uniform_spacing_flag", 1);
    if (Pps->UniformSpacing == 0u) {
      for (I = 0u; I < Pps->NumTileColumnsMinus1; I++) {
        Pps->ColumnWidthMinus1[I] = HpheReadUe (&R, "column_width_minus1");
      }
      for (I = 0u; I < Pps->NumTileRowsMinus1; I++) {
        Pps->RowHeightMinus1[I] = HpheReadUe (&R, "row_height_minus1");
      }
    }
    Pps->LoopFilterAcrossTilesEnabled = HpheReadBits (&R, "loop_filter_across_tiles_enabled_flag", 1);
  }
  Pps->LoopFilterAcrossSlicesEnabled = HpheReadBits (&R, "pps_loop_filter_across_slices_enabled_flag", 1);
  Pps->DeblockingFilterControlPresent = HpheReadBits (&R, "deblocking_filter_control_present_flag", 1);
  if (Pps->DeblockingFilterControlPresent != 0u) {
    Pps->DeblockingFilterOverrideEnabled = HpheReadBits (&R, "deblocking_filter_override_enabled_flag", 1);
    Pps->DeblockingFilterDisabled = HpheReadBits (&R, "pps_deblocking_filter_disabled_flag", 1);
    if (Pps->DeblockingFilterDisabled == 0u) {
      Pps->BetaOffsetDiv2 = HpheReadSe (&R, "pps_beta_offset_div2");
      Pps->TcOffsetDiv2 = HpheReadSe (&R, "pps_tc_offset_div2");
    }
    if (R.Err != HPHE_OK) {
      HpheErrSet (Err, R.Err, R.ErrField, R.ErrValue);
      return R.Err;
    }
    if ((Pps->BetaOffsetDiv2 < -6) || (Pps->BetaOffsetDiv2 > 6)) {
      HpheBitsErr (&R, HPHE_ERR_RANGE, "pps_beta_offset_div2", (uint32_t)Pps->BetaOffsetDiv2);
    }
    if ((Pps->TcOffsetDiv2 < -6) || (Pps->TcOffsetDiv2 > 6)) {
      HpheBitsErr (&R, HPHE_ERR_RANGE, "pps_tc_offset_div2", (uint32_t)Pps->TcOffsetDiv2);
    }
  }
  Pps->PpsScalingListPresent = HpheReadBits (&R, "pps_scaling_list_data_present_flag", 1);
  if (Pps->PpsScalingListPresent != 0u) {
    int SclRc = HpheScalingListData (&R, &Pps->PpsScaling, Err);

    if (SclRc != HPHE_OK) {
      return SclRc;
    }
  }
  Pps->ListsModificationPresent = HpheReadBits (&R, "lists_modification_present_flag", 1);
  Pps->Log2ParallelMergeLevelMinus2 = HpheReadUe (&R, "log2_parallel_merge_level_minus2");
  Pps->SliceSegmentHeaderExtensionPresent = HpheReadBits (&R, "slice_segment_header_extension_present_flag", 1);
  Pps->ExtensionPresent = HpheReadBits (&R, "pps_extension_present_flag", 1);
  if (Pps->ExtensionPresent != 0u) {
    Pps->RangeExtensionFlag = HpheReadBits (&R, "pps_range_extension_flag", 1);
    Pps->MultilayerExtensionFlag = HpheReadBits (&R, "pps_multilayer_extension_flag", 1);
    Pps->ThreeDExtensionFlag = HpheReadBits (&R, "pps_3d_extension_flag", 1);
    Pps->SccExtensionFlag = HpheReadBits (&R, "pps_scc_extension_flag", 1);
    Pps->Extension4Bits = HpheReadBits (&R, "pps_extension_4bits", 4);
  }
  if (R.Err != HPHE_OK) {
    HpheErrSet (Err, R.Err, R.ErrField, R.ErrValue);
    return R.Err;
  }
  if (Pps->RangeExtensionFlag != 0u) {
    HpheErrSet (Err, HPHE_ERR_UNSUPPORTED, "pps_range_extension_flag", 1u);
    return HPHE_ERR_UNSUPPORTED;
  }
  if (Pps->MultilayerExtensionFlag != 0u) {
    HpheErrSet (Err, HPHE_ERR_UNSUPPORTED, "pps_multilayer_extension_flag", 1u);
    return HPHE_ERR_UNSUPPORTED;
  }
  if (Pps->ThreeDExtensionFlag != 0u) {
    HpheErrSet (Err, HPHE_ERR_UNSUPPORTED, "pps_3d_extension_flag", 1u);
    return HPHE_ERR_UNSUPPORTED;
  }
  if (Pps->SccExtensionFlag != 0u) {
    HpheErrSet (Err, HPHE_ERR_UNSUPPORTED, "pps_scc_extension_flag", 1u);
    return HPHE_ERR_UNSUPPORTED;
  }
  return HPHE_OK;
}

/* ---- 片头 -------------------------------------------------------------------------------------------------------- */

#define HPHE_MAX_LT_PICS   32u /* 片头展开后的长期参考个数上限 */
#define HPHE_MAX_REF_LIST  15u /* DXVA_PicParams_HEVC::RefPicList 的项数 */
/* 探针模拟的 DPB 的项数。A.4.2 式 (A-2) 给 MaxDpbSize 的上限 16，sps_max_dec_pic_buffering_minus1
   至多 15；7.4.7.1 与 7.4.8 要求一帧 RPS 的短期与长期项合计不超过它。前一帧的 RPS 有 15 项时，
   这 15 张加上前一帧本身，下一帧解码前 DPB 里有 16 张参考图。RefPicList 只放"用于本帧"的图，
   仍是 15 项。 */
#define HPHE_MAX_DPB       16u
#define HPHE_RPS_LIST       8u /* RefPicSetStCurrBefore/After/LtCurr 的项数 */
#define HPHE_SURFACE_POOL  17u /* 探针的表面池上限：16 个参考加当前帧 */
#define HPHE_MAX_SLICES   600u /* 一帧的片数上限，按 MPP 与 CTB 数取小之前的值 */

/* slice_type 的取值（7.4.7.1）。*/
#define HPHE_SLICE_B 0u
#define HPHE_SLICE_P 1u
#define HPHE_SLICE_I 2u

typedef struct {
  uint32_t NalType;
  uint32_t TemporalId;               /* nuh_temporal_id_plus1 - 1 */
  uint32_t FirstSliceSegmentInPicFlag;
  uint32_t NoOutputOfPriorPicsFlag;
  uint32_t PpsId;
  uint32_t DependentSliceSegment;
  uint32_t SliceSegmentAddress;
  uint32_t SliceType;
  uint32_t PicOutputFlag;
  uint32_t ColourPlaneId;

  uint32_t SlicePicOrderCntLsb;
  uint32_t ShortTermRefPicSetSpsFlag;
  uint32_t ShortTermRefPicSetIdx;
  uint32_t InterRefPicSetPredictionFlag;
  uint32_t DeltaIdxMinus1;
  int32_t  DeltaRps;                 /* 由 delta_rps_sign 与 abs_delta_rps_minus1 展开 */
  uint32_t NumDeltaRef;              /* 预测时参考集合的 NumNegative + NumPositive */
  /* 预测时 j = 0..NumDeltaRef 的两组标志（7.4.8）；use_delta_flag 不出现时存推断值 1。 */
  uint32_t UsedByCurrPicFlag[HPHE_MAX_RPS_PICS + 1u];
  uint32_t UseDeltaFlag[HPHE_MAX_RPS_PICS + 1u];
  uint32_t StRpsBits;                /* short_term_ref_pic_set_sps_flag 之后到集合结束的位数 */
  HPHE_RPS ShortTermRps;             /* 本帧的短期集合（下标用时从 SPS 拷来） */

  uint32_t NumLongTermSps;
  uint32_t NumLongTermPics;
  uint32_t LtIdxSps[HPHE_MAX_LT_PICS];          /* 经 lt_idx_sps 引用的项，其余为 0xFFFFFFFF */
  uint32_t PocLsbLt[HPHE_MAX_LT_PICS];
  uint32_t UsedByCurrPicLt[HPHE_MAX_LT_PICS];
  uint32_t DeltaPocMsbPresent[HPHE_MAX_LT_PICS];
  uint32_t DeltaPocMsbCycleLt[HPHE_MAX_LT_PICS];

  uint32_t TemporalMvpEnabledFlag;
  uint32_t IrapPicFlag;
  uint32_t IdrPicFlag;
  uint32_t IntraPicFlag;             /* IRAP 或唯一的片是 I 片 */
} HPHE_SLICE;

/* ceil(log2(Value))，Value 为 0 或 1 时返回 0。 */
static inline uint32_t
HpheCeilLog2 (uint32_t Value)
{
  uint32_t Bits = 0u;
  uint32_t V = Value;

  if (V <= 1u) {
    return 0u;
  }
  V--;
  while (V != 0u) {
    V >>= 1;
    Bits++;
  }
  return Bits;
}

/* PicSizeInCtbsY：按 CTB 对齐的列数乘行数。 */
static inline uint32_t
HphePicSizeInCtbs (const HPHE_SPS *Sps)
{
  uint32_t Log2Ctb = Sps->Log2MinLumaCbSizeMinus3 + 3u + Sps->Log2DiffMaxMinLumaCbSize;
  uint32_t Ctb = 1u << Log2Ctb;

  if (Ctb == 0u) {
    return 0u;
  }
  return (((Sps->Width + Ctb - 1u) / Ctb) * ((Sps->Height + Ctb - 1u) / Ctb));
}

/* 上面一次给出 Ctb 的位数，这里重算一遍，供片头地址用。 */
static inline uint32_t
HpheSliceAddressBits (const HPHE_SPS *Sps)
{
  return HpheCeilLog2 (HphePicSizeInCtbs (Sps));
}

/*
 * slice_segment_header()（7.3.7.1）从 NAL 头第一个字节起到长期参考与
 * slice_temporal_mvp_enabled_flag 为止。NumDeltaPocsOfRefRpsIdx 与
 * NumBitsForShortTermRPSInSlice 是 DXVA_PicParams_HEVC 的两项，用来核对片头：
 * 显式且预测时项数须等于参考集合的项数；位数从 short_term_ref_pic_set_sps_flag 之后
 * 算起，显式、显式且预测与用 SPS 下标三种写法都要与解析出的位数相同（用 SPS 下标时
 * 含 short_term_ref_pic_set_idx 的位数，与 MPP 的短参考集位数一致）。依赖片段只到
 * slice_segment_address 为止。
 */
static inline int
HpheSliceParse (const uint8_t *Data, size_t Bytes, uint8_t *Rbsp, size_t RbspCap,
                const HPHE_SPS *Sps, const HPHE_PPS *Pps, uint32_t NumDeltaPocsOfRefRpsIdx,
                uint32_t NumBitsForShortTermRps, HPHE_SLICE *Slice, HPHE_ERR *Err)
{
  HPHE_BITS R;
  uint32_t Type;
  uint32_t Layer;
  uint32_t Tid;
  size_t   RbspBytes = 0u;
  size_t   RpsStart;
  int      Rc;

  if (Slice == NULL) {
    HpheErrSet (Err, HPHE_ERR_SYNTAX, "slice", 0u);
    return HPHE_ERR_SYNTAX;
  }
  memset (Slice, 0, sizeof (*Slice));
  HpheErrClear (Err);
  if (Sps->Log2MaxPocLsbMinus4 > 12u) {
    HpheErrSet (Err, HPHE_ERR_RANGE, "log2_max_pic_order_cnt_lsb_minus4",
                Sps->Log2MaxPocLsbMinus4);
    return HPHE_ERR_RANGE;
  }
  if (Bytes < 2u) {
    HpheErrSet (Err, HPHE_ERR_TRUNC, "nal_unit", (uint32_t)Bytes);
    return HPHE_ERR_TRUNC;
  }
  Rc = HpheNalHeader (Data, Bytes, &Type, &Layer, &Tid, Err);
  if (Rc != HPHE_OK) {
    return Rc;
  }
  if ((Type > 9u) && ((Type < 16u) || (Type > 21u))) {
    HpheErrSet (Err, HPHE_ERR_SYNTAX, "nal_unit_type", Type);
    return HPHE_ERR_SYNTAX;
  }
  if (Layer != 0u) {
    HpheErrSet (Err, HPHE_ERR_UNSUPPORTED, "nuh_layer_id", Layer);
    return HPHE_ERR_UNSUPPORTED;
  }
  Rc = HpheUnescape (Data + 2u, Bytes - 2u, Rbsp, RbspCap, &RbspBytes, Err);
  if (Rc != HPHE_OK) {
    return Rc;
  }
  HpheBitsInit (&R, Rbsp, RbspBytes);

  Slice->NalType = Type;
  Slice->TemporalId = (Tid == 0u) ? 0u : (Tid - 1u);
  Slice->IrapPicFlag = ((Type >= 16u) && (Type <= 23u)) ? 1u : 0u;
  Slice->IdrPicFlag = ((Type == 19u) || (Type == 20u)) ? 1u : 0u;
  Slice->FirstSliceSegmentInPicFlag = HpheReadBits (&R, "first_slice_segment_in_pic_flag", 1);
  if (Slice->IrapPicFlag != 0u) {
    Slice->NoOutputOfPriorPicsFlag = HpheReadBits (&R, "no_output_of_prior_pics_flag", 1);
  }
  Slice->PpsId = HpheReadUe (&R, "slice_pic_parameter_set_id");
  if ((R.Err == HPHE_OK) && (Slice->PpsId != Pps->PpsId)) {
    HpheBitsErr (&R, HPHE_ERR_SYNTAX, "slice_pic_parameter_set_id", Slice->PpsId);
  }
  if (Slice->FirstSliceSegmentInPicFlag == 0u) {
    uint32_t AddressBits;

    if (Pps->DependentSliceSegmentsEnabled != 0u) {
      Slice->DependentSliceSegment = HpheReadBits (&R, "dependent_slice_segment_flag", 1);
    }
    AddressBits = HpheSliceAddressBits (Sps);
    Slice->SliceSegmentAddress = HpheReadBits (&R, "slice_segment_address", AddressBits);
    if ((R.Err == HPHE_OK) && (Slice->SliceSegmentAddress >= HphePicSizeInCtbs (Sps))) {
      HpheBitsErr (&R, HPHE_ERR_RANGE, "slice_segment_address", Slice->SliceSegmentAddress);
    }
  }
  if (R.Err != HPHE_OK) {
    HpheErrSet (Err, R.Err, R.ErrField, R.ErrValue);
    return R.Err;
  }
  if (Slice->DependentSliceSegment != 0u) {
    /* 依赖片段的片头没有 slice_type；它沿用同一帧的第一个片段，这里只留 IrapPicFlag。 */
    Slice->IntraPicFlag = Slice->IrapPicFlag;
    return HPHE_OK;
  }

  HpheSkipBits (&R, "slice_reserved_flag", Pps->NumExtraSliceHeaderBits);
  Slice->SliceType = HpheReadUe (&R, "slice_type");
  if ((R.Err == HPHE_OK) && (Slice->SliceType > HPHE_SLICE_I)) {
    HpheBitsErr (&R, HPHE_ERR_SYNTAX, "slice_type", Slice->SliceType);
  }
  Slice->PicOutputFlag = 1u;
  if (Pps->OutputFlagPresent != 0u) {
    Slice->PicOutputFlag = HpheReadBits (&R, "pic_output_flag", 1);
  }
  if (Sps->SeparateColourPlaneFlag != 0u) {
    Slice->ColourPlaneId = HpheReadBits (&R, "colour_plane_id", 2);
  }
  if (R.Err != HPHE_OK) {
    HpheErrSet (Err, R.Err, R.ErrField, R.ErrValue);
    return R.Err;
  }

  if (Slice->IdrPicFlag == 0u) {
    uint32_t PocLsbBits = Sps->Log2MaxPocLsbMinus4 + 4u;

    Slice->SlicePicOrderCntLsb = HpheReadBits (&R, "slice_pic_order_cnt_lsb", PocLsbBits);
    Slice->ShortTermRefPicSetSpsFlag = HpheReadBits (&R, "short_term_ref_pic_set_sps_flag", 1);
    RpsStart = R.BitPos;
    if (Slice->ShortTermRefPicSetSpsFlag != 0u) {
      uint32_t NumSets = Sps->NumShortTermRps;

      if (NumSets == 0u) {
        HpheBitsErr (&R, HPHE_ERR_SYNTAX, "num_short_term_ref_pic_sets", 0u);
      } else {
        if (NumSets > 1u) {
          Slice->ShortTermRefPicSetIdx = HpheReadBits (&R, "short_term_ref_pic_set_idx",
                                                       HpheCeilLog2 (NumSets));
        }
        if ((R.Err == HPHE_OK) && (Slice->ShortTermRefPicSetIdx >= NumSets)) {
          HpheBitsErr (&R, HPHE_ERR_RANGE, "short_term_ref_pic_set_idx",
                       Slice->ShortTermRefPicSetIdx);
        }
        if (R.Err == HPHE_OK) {
          Slice->ShortTermRps = Sps->Rps[Slice->ShortTermRefPicSetIdx];
        }
      }
    } else {
      uint32_t StRpsIdx = Sps->NumShortTermRps;
      uint32_t Pred = 0u;

      if (StRpsIdx != 0u) {
        Pred = HpheReadBits (&R, "inter_ref_pic_set_prediction_flag", 1);
        Slice->InterRefPicSetPredictionFlag = Pred;
      }
      if ((R.Err == HPHE_OK) && (Pred == 0u)) {
        uint32_t NumNeg = HpheReadUe (&R, "num_negative_pics");
        uint32_t NumPos = HpheReadUe (&R, "num_positive_pics");
        uint32_t I;

        if (R.Err != HPHE_OK) {
          HpheErrSet (Err, R.Err, R.ErrField, R.ErrValue);
          return R.Err;
        }
        if ((NumNeg > HPHE_MAX_RPS_PICS) || (NumPos > HPHE_MAX_RPS_PICS) ||
            ((NumNeg + NumPos) > HPHE_MAX_RPS_PICS)) {
          HpheBitsErr (&R, HPHE_ERR_RANGE, "num_negative_pics + num_positive_pics",
                       NumNeg + NumPos);
        } else {
          Slice->ShortTermRps.NumNegative = NumNeg;
          Slice->ShortTermRps.NumPositive = NumPos;
          for (I = 0u; (I < NumNeg) && (R.Err == HPHE_OK); I++) {
            uint32_t Minus1 = HpheReadUe (&R, "delta_poc_s0_minus1");
            uint32_t Used = HpheReadBits (&R, "used_by_curr_pic_s0_flag", 1);

            Slice->ShortTermRps.DeltaPocS0[I] =
                ((I == 0u) ? 0 : Slice->ShortTermRps.DeltaPocS0[I - 1u]) -
                (int32_t)(Minus1 + 1u);
            Slice->ShortTermRps.UsedS0[I] = Used;
          }
          for (I = 0u; (I < NumPos) && (R.Err == HPHE_OK); I++) {
            uint32_t Minus1 = HpheReadUe (&R, "delta_poc_s1_minus1");
            uint32_t Used = HpheReadBits (&R, "used_by_curr_pic_s1_flag", 1);

            Slice->ShortTermRps.DeltaPocS1[I] =
                ((I == 0u) ? 0 : Slice->ShortTermRps.DeltaPocS1[I - 1u]) +
                (int32_t)(Minus1 + 1u);
            Slice->ShortTermRps.UsedS1[I] = Used;
          }
        }
        if ((R.Err == HPHE_OK) && (NumDeltaPocsOfRefRpsIdx != 0u)) {
          HpheBitsErr (&R, HPHE_ERR_SYNTAX, "ucNumDeltaPocsOfRefRpsIdx",
                       NumDeltaPocsOfRefRpsIdx);
        }
      } else if ((R.Err == HPHE_OK) && (Pred != 0u)) {
        uint32_t DeltaIdx = HpheReadUe (&R, "delta_idx_minus1");
        uint32_t RefRpsIdx;
        uint32_t NumDelta;
        uint32_t Used[HPHE_MAX_RPS_PICS + 1u];
        uint32_t UseDelta[HPHE_MAX_RPS_PICS + 1u];
        uint32_t Sign;
        uint32_t AbsMinus1;
        uint32_t J;
        HPHE_ERR E;
        int      Rc2;

        if (R.Err != HPHE_OK) {
          HpheErrSet (Err, R.Err, R.ErrField, R.ErrValue);
          return R.Err;
        }
        if ((DeltaIdx + 1u) > StRpsIdx) {
          HpheBitsErr (&R, HPHE_ERR_RANGE, "delta_idx_minus1", DeltaIdx);
        } else {
          RefRpsIdx = StRpsIdx - (DeltaIdx + 1u);
          NumDelta = Sps->Rps[RefRpsIdx].NumNegative + Sps->Rps[RefRpsIdx].NumPositive;
          Sign = HpheReadBits (&R, "delta_rps_sign", 1);
          AbsMinus1 = HpheReadUe (&R, "abs_delta_rps_minus1");
          if (R.Err != HPHE_OK) {
            HpheErrSet (Err, R.Err, R.ErrField, R.ErrValue);
            return R.Err;
          }
          if (AbsMinus1 > 0x7FFFu) {
            HpheBitsErr (&R, HPHE_ERR_RANGE, "abs_delta_rps_minus1", AbsMinus1);
          } else {
            Slice->DeltaIdxMinus1 = DeltaIdx;
            Slice->DeltaRps = ((Sign != 0u) ? -1 : 1) * (int32_t)(AbsMinus1 + 1u);
            Slice->NumDeltaRef = NumDelta;
            for (J = 0u; (J <= NumDelta) && (R.Err == HPHE_OK); J++) {
              Used[J] = HpheReadBits (&R, "used_by_curr_pic_flag", 1);
              UseDelta[J] = Used[J];
              if (Used[J] == 0u) {
                UseDelta[J] = HpheReadBits (&R, "use_delta_flag", 1);
              }
              Slice->UsedByCurrPicFlag[J] = Used[J];
              Slice->UseDeltaFlag[J] = UseDelta[J];
            }
            if (R.Err == HPHE_OK) {
              Rc2 = HpheStRpsPredicted (&Sps->Rps[RefRpsIdx], Slice->DeltaRps, Used, UseDelta,
                                        &Slice->ShortTermRps, &E);
              if (Rc2 != HPHE_OK) {
                HpheBitsErr (&R, Rc2, E.Field, E.Value);
              }
            }
            if ((R.Err == HPHE_OK) && (NumDeltaPocsOfRefRpsIdx != NumDelta)) {
              HpheBitsErr (&R, HPHE_ERR_SYNTAX, "ucNumDeltaPocsOfRefRpsIdx",
                           NumDeltaPocsOfRefRpsIdx);
            }
          }
        }
      }
    }
    Slice->StRpsBits = (uint32_t)(R.BitPos - RpsStart);
    if ((R.Err == HPHE_OK) && (NumBitsForShortTermRps != Slice->StRpsBits)) {
      HpheBitsErr (&R, HPHE_ERR_SYNTAX, "wNumBitsForShortTermRPSInSlice",
                   NumBitsForShortTermRps);
    }
    if (R.Err != HPHE_OK) {
      HpheErrSet (Err, R.Err, R.ErrField, R.ErrValue);
      return R.Err;
    }

    if (Sps->LongTermPicsPresent != 0u) {
      uint32_t Total;
      uint32_t I;

      if (Sps->NumLongTermSps > 0u) {
        Slice->NumLongTermSps = HpheReadUe (&R, "num_long_term_sps");
        if ((R.Err == HPHE_OK) && (Slice->NumLongTermSps > Sps->NumLongTermSps)) {
          HpheBitsErr (&R, HPHE_ERR_RANGE, "num_long_term_sps", Slice->NumLongTermSps);
        }
      }
      Slice->NumLongTermPics = HpheReadUe (&R, "num_long_term_pics");
      if (R.Err != HPHE_OK) {
        HpheErrSet (Err, R.Err, R.ErrField, R.ErrValue);
        return R.Err;
      }
      Total = Slice->NumLongTermSps + Slice->NumLongTermPics;
      if (Total > HPHE_MAX_LT_PICS) {
        HpheBitsErr (&R, HPHE_ERR_RANGE, "num_long_term_sps + num_long_term_pics", Total);
      }
      for (I = 0u; (I < HPHE_MAX_LT_PICS) && (I < Total); I++) {
        Slice->LtIdxSps[I] = 0xFFFFFFFFu;
        if (I < Slice->NumLongTermSps) {
          uint32_t Idx = 0u;

          if (Sps->NumLongTermSps > 1u) {
            Idx = HpheReadBits (&R, "lt_idx_sps", HpheCeilLog2 (Sps->NumLongTermSps));
          }
          if ((R.Err == HPHE_OK) && (Idx >= Sps->NumLongTermSps)) {
            HpheBitsErr (&R, HPHE_ERR_RANGE, "lt_idx_sps", Idx);
            break;
          }
          Slice->LtIdxSps[I] = Idx;
          Slice->PocLsbLt[I] = Sps->LtPocLsbSps[Idx];
          Slice->UsedByCurrPicLt[I] = Sps->LtUsedSps[Idx];
        } else {
          Slice->PocLsbLt[I] = HpheReadBits (&R, "poc_lsb_lt",
                                            Sps->Log2MaxPocLsbMinus4 + 4u);
          Slice->UsedByCurrPicLt[I] = HpheReadBits (&R, "used_by_curr_pic_lt_flag", 1);
        }
        Slice->DeltaPocMsbPresent[I] = HpheReadBits (&R, "delta_poc_msb_present_flag", 1);
        if ((R.Err == HPHE_OK) && (Slice->DeltaPocMsbPresent[I] != 0u)) {
          Slice->DeltaPocMsbCycleLt[I] = HpheReadUe (&R, "delta_poc_msb_cycle_lt");
        }
      }
    }
    if (Sps->TemporalMvpEnabled != 0u) {
      Slice->TemporalMvpEnabledFlag = HpheReadBits (&R, "slice_temporal_mvp_enabled_flag", 1);
    }
  }
  Slice->IntraPicFlag = ((Slice->IrapPicFlag != 0u) || (Slice->SliceType == HPHE_SLICE_I))
      ? 1u : 0u;

  if (R.Err != HPHE_OK) {
    HpheErrSet (Err, R.Err, R.ErrField, R.ErrValue);
    return R.Err;
  }
  return HPHE_OK;
}


/* ---- 参数集 NAL 的入口 ------------------------------------------------------------------------------------------ */

/*
 * 从一段 SPS NAL（Data 从 NAL 头第一个字节起，到 NAL 末尾）解析 SPS。Rbsp 是调用方给的
 * 临时缓冲，容量须不小于 Bytes；去防竞争字节后的 RBSP 只在这个调用里用到。层号不是 0
 * 的参数集按不支持拒绝（本探针只解单层码流）。
 */
static inline int
HpheParseSpsNal (const uint8_t *Data, size_t Bytes, uint8_t *Rbsp, size_t RbspCap,
                 HPHE_SPS *Sps, HPHE_ERR *Err)
{
  uint32_t Type;
  uint32_t Layer;
  uint32_t Tid;
  size_t   RbspBytes = 0u;
  int      Rc;

  if (Bytes < 2u) {
    HpheErrSet (Err, HPHE_ERR_TRUNC, "nal_unit", (uint32_t)Bytes);
    return HPHE_ERR_TRUNC;
  }
  Rc = HpheNalHeader (Data, Bytes, &Type, &Layer, &Tid, Err);
  if (Rc != HPHE_OK) {
    return Rc;
  }
  if (Type != HPHE_NAL_SPS) {
    HpheErrSet (Err, HPHE_ERR_SYNTAX, "nal_unit_type", Type);
    return HPHE_ERR_SYNTAX;
  }
  if (Layer != 0u) {
    HpheErrSet (Err, HPHE_ERR_UNSUPPORTED, "nuh_layer_id", Layer);
    return HPHE_ERR_UNSUPPORTED;
  }
  Rc = HpheUnescape (Data + 2, Bytes - 2u, Rbsp, RbspCap, &RbspBytes, Err);
  if (Rc != HPHE_OK) {
    return Rc;
  }
  return HpheSpsParse (Rbsp, RbspBytes, Sps, Err);
}

/* 同上，PPS。 */
static inline int
HpheParsePpsNal (const uint8_t *Data, size_t Bytes, uint8_t *Rbsp, size_t RbspCap,
                 HPHE_PPS *Pps, HPHE_ERR *Err)
{
  uint32_t Type;
  uint32_t Layer;
  uint32_t Tid;
  size_t   RbspBytes = 0u;
  int      Rc;

  if (Bytes < 2u) {
    HpheErrSet (Err, HPHE_ERR_TRUNC, "nal_unit", (uint32_t)Bytes);
    return HPHE_ERR_TRUNC;
  }
  Rc = HpheNalHeader (Data, Bytes, &Type, &Layer, &Tid, Err);
  if (Rc != HPHE_OK) {
    return Rc;
  }
  if (Type != HPHE_NAL_PPS) {
    HpheErrSet (Err, HPHE_ERR_SYNTAX, "nal_unit_type", Type);
    return HPHE_ERR_SYNTAX;
  }
  if (Layer != 0u) {
    HpheErrSet (Err, HPHE_ERR_UNSUPPORTED, "nuh_layer_id", Layer);
    return HPHE_ERR_UNSUPPORTED;
  }
  Rc = HpheUnescape (Data + 2, Bytes - 2u, Rbsp, RbspCap, &RbspBytes, Err);
  if (Rc != HPHE_OK) {
    return Rc;
  }
  return HphePpsParse (Rbsp, RbspBytes, Pps, Err);
}

/*
 * 选本帧要用的缩放表：PPS 里带了数据时用 PPS 的，否则 SPS 里带了数据时用 SPS 的，
 * 否则 scaling_list_enabled_flag 为 1 时把缺省表填进 Scratch 并用它，都不成立时返回
 * NULL。与 mesa 的 vk_video_derive_h265_scaling_list 同一顺序。表按扫描位置存放。
 */
static inline const HPHE_SCALING *
HpheScalingSelect (const HPHE_SPS *Sps, const HPHE_PPS *Pps, HPHE_SCALING *Scratch)
{
  if ((Pps != NULL) && (Pps->PpsScalingListPresent != 0u)) {
    return &Pps->PpsScaling;
  }
  if ((Sps != NULL) && (Sps->SpsScalingListPresent != 0u)) {
    return &Sps->SpsScaling;
  }
  if ((Sps != NULL) && (Sps->ScalingListEnabled != 0u)) {
    if (Scratch != NULL) {
      HpheScalingDefault (Scratch);
    }
    return Scratch;
  }
  return NULL;
}

/* ---- POC（8.3.1） ------------------------------------------------------------------------------------------------- */

/*
 * prevTid0Pic 的两个取值：前一帧 TemporalId 为 0 的图的 slice_pic_order_cnt_lsb 与
 * PicOrderCntMsb。IDR 与 no_output_of_prior_pics_flag 为 1 的 IRAP 不用这两个值。
 */
typedef struct {
  int32_t PrevTid0PocMsb;
  int32_t PrevTid0PocLsb;
} HPHE_POC_STATE;

/* 8.3.1：由 POC 低位、上一帧的 Msb/Lsb 与 IDR、IRAP 的标志推出 CurrPicOrderCntVal。 */
static inline int
HphePocDerive (const HPHE_SPS *Sps, const HPHE_SLICE *Slice, const HPHE_POC_STATE *Prev,
               int32_t *Poc, HPHE_ERR *Err)
{
  int64_t  MaxPocLsb = (int64_t)1 << (Sps->Log2MaxPocLsbMinus4 + 4u);
  int64_t  PrevMsb = 0;
  int64_t  PrevLsb = 0;
  int64_t  Msb = 0;
  int64_t  Lsb = (int64_t)Slice->SlicePicOrderCntLsb;
  int64_t  Value;

  HpheErrClear (Err);
  if (Sps->Log2MaxPocLsbMinus4 > 12u) {
    HpheErrSet (Err, HPHE_ERR_RANGE, "log2_max_pic_order_cnt_lsb_minus4",
                Sps->Log2MaxPocLsbMinus4);
    return HPHE_ERR_RANGE;
  }
  if (Slice->IdrPicFlag == 0u) {
    if ((Slice->IrapPicFlag != 0u) && (Slice->NoOutputOfPriorPicsFlag != 0u)) {
      PrevMsb = 0;
      PrevLsb = 0;
    } else if (Prev != NULL) {
      PrevMsb = Prev->PrevTid0PocMsb;
      PrevLsb = Prev->PrevTid0PocLsb;
    }
    if ((Lsb < PrevLsb) && ((PrevLsb - Lsb) >= (MaxPocLsb / 2))) {
      Msb = PrevMsb + MaxPocLsb;
    } else if ((Lsb > PrevLsb) && ((Lsb - PrevLsb) > (MaxPocLsb / 2))) {
      Msb = PrevMsb - MaxPocLsb;
    } else {
      Msb = PrevMsb;
    }
  }
  Value = Msb + Lsb;
  if ((Value < -2147483648ll) || (Value > 2147483647ll)) {
    HpheErrSet (Err, HPHE_ERR_RANGE, "CurrPicOrderCntVal", (uint32_t)Value);
    return HPHE_ERR_RANGE;
  }
  if (Poc != NULL) {
    *Poc = (int32_t)Value;
  }
  return HPHE_OK;
}

/* 一帧解完之后更新 prevTid0Pic；TemporalId 不是 0 的图不更新。 */
static inline void
HphePocUpdate (HPHE_POC_STATE *Prev, const HPHE_SLICE *Slice, int32_t Poc)
{
  uint32_t Lsb = (Slice->IdrPicFlag != 0u) ? 0u : Slice->SlicePicOrderCntLsb;

  if ((Prev == NULL) || (Slice->TemporalId != 0u)) {
    return;
  }
  Prev->PrevTid0PocLsb = (int32_t)Lsb;
  Prev->PrevTid0PocMsb = (int32_t)((int64_t)Poc - (int64_t)Lsb);
}

/*
 * 与 HphePocDerive 相同的式 8-1，另收调用方算出的 NoRaslOutputFlag：第 8.3.1 节的"高位取 0"
 * 只在"IRAP 且 NoRaslOutputFlag 为 1"时成立，而 NoRaslOutputFlag 与片头的
 * no_output_of_prior_pics_flag 不是同一条（IDR、BLA、码流第一张与紧跟 EOS 的 CRA 才是 1）。
 * 旧函数给向量生成器与既有单测用，不动；一致性码流的建段改调这一个。
 */
static inline int
HphePocDeriveEx (const HPHE_SPS *Sps, const HPHE_SLICE *Slice, uint32_t NoRaslOutputFlag,
                 const HPHE_POC_STATE *Prev, int32_t *Poc, HPHE_ERR *Err)
{
  int64_t  MaxPocLsb = (int64_t)1 << (Sps->Log2MaxPocLsbMinus4 + 4u);
  int64_t  PrevMsb = 0;
  int64_t  PrevLsb = 0;
  int64_t  Msb = 0;
  int64_t  Lsb = (int64_t)Slice->SlicePicOrderCntLsb;
  int64_t  Value;

  HpheErrClear (Err);
  if (Sps->Log2MaxPocLsbMinus4 > 12u) {
    HpheErrSet (Err, HPHE_ERR_RANGE, "log2_max_pic_order_cnt_lsb_minus4",
                Sps->Log2MaxPocLsbMinus4);
    return HPHE_ERR_RANGE;
  }
  /* IDR 与 NoRaslOutputFlag 为 1 的 IRAP：高位直接取 0，不参与式 8-1 的比较（8.3.1）。 */
  if ((Slice->IdrPicFlag == 0u) &&
      ((Slice->IrapPicFlag == 0u) || (NoRaslOutputFlag == 0u))) {
    if (Prev != NULL) {
      PrevMsb = Prev->PrevTid0PocMsb;
      PrevLsb = Prev->PrevTid0PocLsb;
    }
    if ((Lsb < PrevLsb) && ((PrevLsb - Lsb) >= (MaxPocLsb / 2))) {
      Msb = PrevMsb + MaxPocLsb;
    } else if ((Lsb > PrevLsb) && ((Lsb - PrevLsb) > (MaxPocLsb / 2))) {
      Msb = PrevMsb - MaxPocLsb;
    } else {
      Msb = PrevMsb;
    }
  }
  Value = Msb + Lsb;
  if ((Value < -2147483648ll) || (Value > 2147483647ll)) {
    HpheErrSet (Err, HPHE_ERR_RANGE, "CurrPicOrderCntVal", (uint32_t)Value);
    return HPHE_ERR_RANGE;
  }
  if (Poc != NULL) {
    *Poc = (int32_t)Value;
  }
  return HPHE_OK;
}

/*
 * 一帧解完之后更新 prevTid0Pic（8.3.1）：TemporalId 不是 0 的图不更新（与 HphePocUpdate 相同），
 * 另排除 RASL（8、9）、RADL（6、7）与子层非参考图（SLNR：NAL 类型不大于 14 且为偶数，含保留的
 * 10、12、14）。这三类图的样本不被同一子层的后续图引用，不能当作下一张图的高位基准。
 */
static inline void
HphePocUpdateEx (HPHE_POC_STATE *Prev, const HPHE_SLICE *Slice, int32_t Poc)
{
  uint32_t Lsb = (Slice->IdrPicFlag != 0u) ? 0u : Slice->SlicePicOrderCntLsb;
  uint32_t Type = Slice->NalType;

  if ((Prev == NULL) || (Slice->TemporalId != 0u)) {
    return;
  }
  if ((Type == 6u) || (Type == 7u) || (Type == 8u) || (Type == 9u)) {
    return;
  }
  if ((Type <= 14u) && ((Type & 1u) == 0u)) {
    return;
  }
  Prev->PrevTid0PocLsb = (int32_t)Lsb;
  Prev->PrevTid0PocMsb = (int32_t)((int64_t)Poc - (int64_t)Lsb);
}

/* ---- 参考集与 DPB（8.3.2） --------------------------------------------------------------------------------------- */

/* DPB 的一项。Valid 为 0 时其余字段不用。 */
typedef struct {
  uint32_t Valid;
  uint32_t Surface; /* Index7Bits */
  int32_t  Poc;
  uint32_t LongTerm;
} HPHE_DPB_PIC;

/* DPB 是定位置的表：一张图进表后留在同一项，直到被移出；移出留下空项（Valid 为 0），下一张
   新图先填最前面的空项。Count 是用到的项数（最后一个有效项的下标加一），中间可以有空项。
   表项的次序就是 RefPicList 的次序，与 MPP 的解析器一致（它的 DPB 数组同样给新图取第一个
   空位，RefPicList 按数组下标填）。差别：MPP 的数组项要等图既离开参考集、又已输出才空出，
   本表只按参考集移出；一张图离开参考集时还没有输出的，后面新图的位置两边可以不同。 */
typedef struct {
  uint32_t    Count;
  HPHE_DPB_PIC Pic[HPHE_MAX_DPB];
} HPHE_DPB;

/* 一帧推出的三个参考集合与 RefPicList。集合的项是 RefPicList 的下标，0xFF 表示无效。 */
typedef struct {
  uint32_t RefListCount;
  HPHE_DPB_PIC RefList[HPHE_MAX_REF_LIST];
  uint32_t StCurrBefore[HPHE_RPS_LIST];
  uint32_t StCurrAfter[HPHE_RPS_LIST];
  uint32_t LtCurr[HPHE_RPS_LIST];
  uint32_t NumBefore;
  uint32_t NumAfter;
  uint32_t NumLt;
} HPHE_REF_SET;

static inline void
HpheDpbClear (HPHE_DPB *Dpb)
{
  memset (Dpb, 0, sizeof (*Dpb));
}

/* 加一帧参考：放进最前面的空项，没有空项时接在表尾。HPHE_MAX_DPB 项都有图时拒绝，调用方先在
   8.3.3 的时机移走不用的图。 */
static inline int
HpheDpbAdd (HPHE_DPB *Dpb, uint32_t Surface, int32_t Poc, uint32_t LongTerm, HPHE_ERR *Err)
{
  uint32_t I = 0u;

  while ((I < Dpb->Count) && (Dpb->Pic[I].Valid != 0u)) {
    I++;
  }
  if (I >= HPHE_MAX_DPB) {
    HpheErrSet (Err, HPHE_ERR_RANGE, "DPB.Count", Dpb->Count + 1u);
    return HPHE_ERR_RANGE;
  }
  Dpb->Pic[I].Valid = 1u;
  Dpb->Pic[I].Surface = Surface;
  Dpb->Pic[I].Poc = Poc;
  Dpb->Pic[I].LongTerm = (LongTerm != 0u) ? 1u : 0u;
  if (I == Dpb->Count) {
    Dpb->Count++;
  }
  return HPHE_OK;
}

/* 按 POC 与长期标志找 DPB 的项；找到时返回 1 并写下标。 */
static inline int
HpheDpbFind (const HPHE_DPB *Dpb, int32_t Poc, uint32_t LongTerm, uint32_t *Index)
{
  uint32_t I;

  for (I = 0u; I < Dpb->Count; I++) {
    if ((Dpb->Pic[I].Valid != 0u) && (Dpb->Pic[I].Poc == Poc) &&
        (Dpb->Pic[I].LongTerm == ((LongTerm != 0u) ? 1u : 0u))) {
      if (Index != NULL) {
        *Index = I;
      }
      return 1;
    }
  }
  return 0;
}

/*
 * 片头第 I 项长期参考的 pocLt 与找图口径（8.3.2 式 (8-5) 之后的循环）。
 * delta_poc_msb_present_flag 为 0 时 *UseMsb 为 0，*PocLt 是低位 PocLsbLt，找图时比
 * PicOrderCntVal & (MaxPicOrderCntLsb - 1)；为 1 时 *UseMsb 为 1，*PocLt 是完整 POC
 * PocLsbLt + PicOrderCntVal - DeltaPocMsbCycleLt * MaxPicOrderCntLsb -
 * (PicOrderCntVal & (MaxPicOrderCntLsb - 1))，找图时比完整 POC。
 * HPHE_SLICE.DeltaPocMsbCycleLt 存语法原值（不出现时为 0），这里按式 (7-52) 累加：第 0 项与第
 * num_long_term_sps 项取本项原值，其余加上前一项的累加值，即从所在一组的第一项加到第 I 项。
 * 完整 POC 越出 32 位时拒绝（HPHE_ERR_RANGE，字段 pocLt）。
 */
static inline int
HpheSliceLtPoc (const HPHE_SPS *Sps, const HPHE_SLICE *Slice, int32_t CurrPoc, uint32_t I,
                int32_t *PocLt, uint32_t *UseMsb, HPHE_ERR *Err)
{
  int64_t  MaxPocLsb;
  int64_t  Cycle = 0;
  int64_t  Value;
  uint32_t J;

  if (Sps->Log2MaxPocLsbMinus4 > 12u) {
    HpheErrSet (Err, HPHE_ERR_RANGE, "log2_max_pic_order_cnt_lsb_minus4",
                Sps->Log2MaxPocLsbMinus4);
    return HPHE_ERR_RANGE;
  }
  if (I >= HPHE_MAX_LT_PICS) {
    HpheErrSet (Err, HPHE_ERR_RANGE, "num_long_term_sps + num_long_term_pics", I + 1u);
    return HPHE_ERR_RANGE;
  }
  MaxPocLsb = (int64_t)1 << (Sps->Log2MaxPocLsbMinus4 + 4u);
  *UseMsb = (Slice->DeltaPocMsbPresent[I] != 0u) ? 1u : 0u;
  if (*UseMsb == 0u) {
    *PocLt = (int32_t)Slice->PocLsbLt[I];
    return HPHE_OK;
  }
  for (J = (I >= Slice->NumLongTermSps) ? Slice->NumLongTermSps : 0u; J <= I; J++) {
    Cycle += (int64_t)Slice->DeltaPocMsbCycleLt[J];
  }
  Value = (int64_t)Slice->PocLsbLt[I] + (int64_t)CurrPoc - Cycle * MaxPocLsb -
          ((int64_t)CurrPoc & (MaxPocLsb - 1));
  if ((Value < -2147483648ll) || (Value > 2147483647ll)) {
    HpheErrSet (Err, HPHE_ERR_RANGE, "pocLt", (uint32_t)Value);
    return HPHE_ERR_RANGE;
  }
  *PocLt = (int32_t)Value;
  return HPHE_OK;
}

/*
 * 按长期参考的口径在 DPB 的有效项里找图：UseMsb 为 0 时比 Poc & (MaxPocLsb - 1)，为 1 时比完整
 * POC。LongTermOnly 为 1 时只看已标成长期的项。返回匹配的项数（不带 MSB 时可以多于一个，由
 * 调用方按码流错误拒绝），Index 写第一个匹配项的下标。
 */
static inline uint32_t
HpheDpbFindLt (const HPHE_DPB *Dpb, int64_t MaxPocLsb, int32_t PocLt, uint32_t UseMsb,
               uint32_t LongTermOnly, uint32_t *Index)
{
  uint32_t Found = 0u;
  uint32_t I;

  for (I = 0u; I < Dpb->Count; I++) {
    int64_t Poc = (int64_t)Dpb->Pic[I].Poc;

    if ((Dpb->Pic[I].Valid == 0u) || ((LongTermOnly != 0u) && (Dpb->Pic[I].LongTerm == 0u))) {
      continue;
    }
    if (((UseMsb != 0u) && (Poc == (int64_t)PocLt)) ||
        ((UseMsb == 0u) && ((Poc & (MaxPocLsb - 1)) == (int64_t)PocLt))) {
      if ((Found == 0u) && (Index != NULL)) {
        *Index = I;
      }
      Found++;
    }
  }
  return Found;
}

static inline void
HpheRefSetClear (HPHE_REF_SET *Set)
{
  memset (Set, 0, sizeof (*Set));
  memset (Set->StCurrBefore, 0xFF, sizeof (Set->StCurrBefore));
  memset (Set->StCurrAfter, 0xFF, sizeof (Set->StCurrAfter));
  memset (Set->LtCurr, 0xFF, sizeof (Set->LtCurr));
}

/*
 * 8.3.2：短期集合里 used 的项按完整 POC 只在短期图（LongTerm 为 0）里找；长期参考里 used 的
 * 项按 HpheSliceLtPoc 的口径（不带 MSB 比低位，带 MSB 比完整 POC）只在已标成长期的图
 * （LongTerm 为 1）里找。找不到时拒绝（HPHE_ERR_STATE）；不带 MSB 而按低位找到多于一张时
 * 按码流错误拒绝（HPHE_ERR_SYNTAX，字段 PocLsbLt，7.4.7.1）。长期标记由调用方先做：一致性
 * 码流路径与向量生成器传入的 Dpb 已经过 vdecprobe_hevcdpb.h 的 VcfHevcDpbForFrame；直接调用
 * 本函数而不做标记的程序，DPB 里没有长期图，用到长期参考的帧在这里拒绝。
 * RefPicList 按项序收入 DPB 的全部有效项，跳过空项（DPB 是定位置的表，移出后中间可以有
 * 空项；MPP 的 fill_picture_parameters 同样跳过空位、紧排 RefPicList）。有效项多于
 * RefPicList 的 15 项时拒绝（HPHE_ERR_RANGE，字段 RefPicList，取值为有效项数）；DPB 本身可以
 * 有 16 项（HPHE_MAX_DPB）。集合里存 RefPicList 的下标，未用的项写 0xFF。
 */
static inline int
HpheRpsDerive (const HPHE_SPS *Sps, const HPHE_SLICE *Slice, int32_t CurrPoc,
               const HPHE_DPB *Dpb, HPHE_REF_SET *Set, HPHE_ERR *Err)
{
  int64_t  MaxPocLsb = (int64_t)1 << (Sps->Log2MaxPocLsbMinus4 + 4u);
  uint32_t RefIndex[HPHE_MAX_DPB]; /* DPB 的下标 → RefPicList 的下标 */
  uint32_t Valid = 0u;
  uint32_t I;

  HpheErrClear (Err);
  HpheRefSetClear (Set);
  if (Sps->Log2MaxPocLsbMinus4 > 12u) {
    HpheErrSet (Err, HPHE_ERR_RANGE, "log2_max_pic_order_cnt_lsb_minus4",
                Sps->Log2MaxPocLsbMinus4);
    return HPHE_ERR_RANGE;
  }
  /* RefPicList 收 Dpb 的全部有效项：多于 15 项时放不下，拒绝并写有效项数。 */
  for (I = 0u; (I < Dpb->Count) && (I < HPHE_MAX_DPB); I++) {
    Valid += (Dpb->Pic[I].Valid != 0u) ? 1u : 0u;
  }
  if (Valid > HPHE_MAX_REF_LIST) {
    HpheErrSet (Err, HPHE_ERR_RANGE, "RefPicList", Valid);
    return HPHE_ERR_RANGE;
  }
  for (I = 0u; (I < Dpb->Count) && (I < HPHE_MAX_DPB); I++) {
    RefIndex[I] = 0xFFu;
    if (Dpb->Pic[I].Valid != 0u) {
      RefIndex[I] = Set->RefListCount;
      Set->RefList[Set->RefListCount] = Dpb->Pic[I];
      Set->RefListCount++;
    }
  }

  for (I = 0u; I < Slice->ShortTermRps.NumNegative; I++) {
    if (Slice->ShortTermRps.UsedS0[I] != 0u) {
      int64_t Expected = (int64_t)CurrPoc + Slice->ShortTermRps.DeltaPocS0[I];
      uint32_t Index;

      if ((Expected < -2147483648ll) || (Expected > 2147483647ll) ||
          (HpheDpbFind (Dpb, (int32_t)Expected, 0u, &Index) == 0)) {
        HpheErrSet (Err, HPHE_ERR_STATE, "RefPicSetStCurrBefore", (uint32_t)Expected);
        return HPHE_ERR_STATE;
      }
      if (Set->NumBefore >= HPHE_RPS_LIST) {
        HpheErrSet (Err, HPHE_ERR_RANGE, "RefPicSetStCurrBefore", Set->NumBefore + 1u);
        return HPHE_ERR_RANGE;
      }
      Set->StCurrBefore[Set->NumBefore] = RefIndex[Index];
      Set->NumBefore++;
    }
  }
  for (I = 0u; I < Slice->ShortTermRps.NumPositive; I++) {
    if (Slice->ShortTermRps.UsedS1[I] != 0u) {
      int64_t Expected = (int64_t)CurrPoc + Slice->ShortTermRps.DeltaPocS1[I];
      uint32_t Index;

      if ((Expected < -2147483648ll) || (Expected > 2147483647ll) ||
          (HpheDpbFind (Dpb, (int32_t)Expected, 0u, &Index) == 0)) {
        HpheErrSet (Err, HPHE_ERR_STATE, "RefPicSetStCurrAfter", (uint32_t)Expected);
        return HPHE_ERR_STATE;
      }
      if (Set->NumAfter >= HPHE_RPS_LIST) {
        HpheErrSet (Err, HPHE_ERR_RANGE, "RefPicSetStCurrAfter", Set->NumAfter + 1u);
        return HPHE_ERR_RANGE;
      }
      Set->StCurrAfter[Set->NumAfter] = RefIndex[Index];
      Set->NumAfter++;
    }
  }
  {
    uint32_t Total = Slice->NumLongTermSps + Slice->NumLongTermPics;

    for (I = 0u; I < Total; I++) {
      int32_t  PocLt = 0;
      uint32_t UseMsb = 0u;
      uint32_t Index = 0u;
      uint32_t Found;
      int      Rc;

      if (Slice->UsedByCurrPicLt[I] == 0u) {
        continue;
      }
      Rc = HpheSliceLtPoc (Sps, Slice, CurrPoc, I, &PocLt, &UseMsb, Err);
      if (Rc != HPHE_OK) {
        return Rc;
      }
      Found = HpheDpbFindLt (Dpb, MaxPocLsb, PocLt, UseMsb, 1u, &Index);
      if (Found == 0u) {
        HpheErrSet (Err, HPHE_ERR_STATE, "RefPicSetLtCurr", (uint32_t)PocLt);
        return HPHE_ERR_STATE;
      }
      if (Found > 1u) {
        /* 7.4.7.1：同一低位的参考多于一个时 delta_poc_msb_present_flag 必须为 1。 */
        HpheErrSet (Err, HPHE_ERR_SYNTAX, "PocLsbLt", (uint32_t)PocLt);
        return HPHE_ERR_SYNTAX;
      }
      if (Set->NumLt >= HPHE_RPS_LIST) {
        HpheErrSet (Err, HPHE_ERR_RANGE, "RefPicSetLtCurr", Set->NumLt + 1u);
        return HPHE_ERR_RANGE;
      }
      Set->LtCurr[Set->NumLt] = RefIndex[Index];
      Set->NumLt++;
    }
  }
  return HPHE_OK;
}

/* ---- 表面分配 ---------------------------------------------------------------------------------------------------- */

/* 表面池：Used 为 1 表示这一号已分给某一帧，释放之后才能再分。 */
typedef struct {
  uint32_t Used[HPHE_SURFACE_POOL];
  uint32_t Count;
} HPHE_SURFACES;

static inline void
HpheSurfacesClear (HPHE_SURFACES *Surfaces)
{
  memset (Surfaces, 0, sizeof (*Surfaces));
}

/* 取最小的、既没有分配也没有被 DPB 占用的号。17 个号都占着时拒绝。 */
static inline int
HpheSurfaceAlloc (HPHE_SURFACES *Surfaces, const HPHE_DPB *Dpb, uint32_t *Surface,
                  HPHE_ERR *Err)
{
  uint32_t I;

  for (I = 0u; I < HPHE_SURFACE_POOL; I++) {
    uint32_t J;
    uint32_t InDpb = 0u;

    if (Surfaces->Used[I] != 0u) {
      continue;
    }
    for (J = 0u; (Dpb != NULL) && (J < Dpb->Count); J++) {
      if ((Dpb->Pic[J].Valid != 0u) && (Dpb->Pic[J].Surface == I)) {
        InDpb = 1u;
      }
    }
    if (InDpb == 0u) {
      Surfaces->Used[I] = 1u;
      Surfaces->Count++;
      if (Surface != NULL) {
        *Surface = I;
      }
      return HPHE_OK;
    }
  }
  HpheErrSet (Err, HPHE_ERR_RANGE, "surface pool", HPHE_SURFACE_POOL);
  return HPHE_ERR_RANGE;
}

static inline void
HpheSurfaceRelease (HPHE_SURFACES *Surfaces, uint32_t Surface)
{
  if ((Surfaces == NULL) || (Surface >= HPHE_SURFACE_POOL)) {
    return;
  }
  if (Surfaces->Used[Surface] != 0u) {
    Surfaces->Used[Surface] = 0u;
    if (Surfaces->Count > 0u) {
      Surfaces->Count--;
    }
  }
}

/* ---- 三种 DXVA 结构 ---------------------------------------------------------------------------------------------- */

/* DXVA 的无效图项：0xFF 与 0x7F 都表示没有这一项（与库的参考表一致）。 */
static inline int
HphePicEntryValid (uint8_t PicEntry)
{
  return ((PicEntry != 0xFFu) && (PicEntry != 0x7Fu)) ? 1 : 0;
}

/*
 * 按 SDK 的 um/dxva.h 填 DXVA_PicParams_HEVC。Sps、Pps 与 Slice 是参数集、片头的解析
 * 结果，Set 是 8.3.2 推出的参考集，CurrSurface 是当前帧的表面号，CurrPoc 是
 * CurrPicOrderCntVal，FeedbackNumber 原样写进 StatusReportFeedbackNumber。
 * 参考表与 POC 表按 Set 的顺序填，未用的项写 0xFF 与 0。
 */
static inline int
HpheFillPicParams (const HPHE_SPS *Sps, const HPHE_PPS *Pps, const HPHE_SLICE *Slice,
                   uint32_t CurrSurface, const HPHE_REF_SET *Set, int32_t CurrPoc,
                   uint32_t FeedbackNumber, DXVA_PicParams_HEVC *Params, HPHE_ERR *Err)
{
  uint32_t Log2MinCb;
  uint32_t I;

  HpheErrClear (Err);
  if (CurrSurface >= HPHE_SURFACE_POOL) {
    HpheErrSet (Err, HPHE_ERR_RANGE, "CurrPic.Index7Bits", CurrSurface);
    return HPHE_ERR_RANGE;
  }
  if (Sps->NumShortTermRps > HPHE_MAX_RPS) {
    HpheErrSet (Err, HPHE_ERR_RANGE, "num_short_term_ref_pic_sets", Sps->NumShortTermRps);
    return HPHE_ERR_RANGE;
  }
  if (Sps->NumLongTermSps > HPHE_MAX_LT_SPS) {
    HpheErrSet (Err, HPHE_ERR_RANGE, "num_long_term_ref_pics_sps", Sps->NumLongTermSps);
    return HPHE_ERR_RANGE;
  }
  if (Set->RefListCount > HPHE_MAX_REF_LIST) {
    HpheErrSet (Err, HPHE_ERR_RANGE, "RefPicList", Set->RefListCount);
    return HPHE_ERR_RANGE;
  }
  memset (Params, 0, sizeof (*Params));
  Log2MinCb = Sps->Log2MinLumaCbSizeMinus3 + 3u;
  Params->PicWidthInMinCbsY = (USHORT)(Sps->Width >> Log2MinCb);
  Params->PicHeightInMinCbsY = (USHORT)(Sps->Height >> Log2MinCb);
  Params->chroma_format_idc = (USHORT)Sps->ChromaFormatIdc;
  Params->separate_colour_plane_flag = (USHORT)Sps->SeparateColourPlaneFlag;
  Params->bit_depth_luma_minus8 = (USHORT)Sps->BitDepthLumaMinus8;
  Params->bit_depth_chroma_minus8 = (USHORT)Sps->BitDepthChromaMinus8;
  Params->log2_max_pic_order_cnt_lsb_minus4 = (USHORT)Sps->Log2MaxPocLsbMinus4;
  Params->NoPicReorderingFlag = (Sps->MaxNumReorderPics == 0u) ? 1u : 0u;
  Params->NoBiPredFlag = 0u;
  Params->ReservedBits1 = 0u;

  Params->CurrPic.bPicEntry = (UCHAR)CurrSurface;
  Params->sps_max_dec_pic_buffering_minus1 = (UCHAR)Sps->MaxDecPicBufferingMinus1;
  Params->log2_min_luma_coding_block_size_minus3 = (UCHAR)Sps->Log2MinLumaCbSizeMinus3;
  Params->log2_diff_max_min_luma_coding_block_size = (UCHAR)Sps->Log2DiffMaxMinLumaCbSize;
  Params->log2_min_transform_block_size_minus2 = (UCHAR)Sps->Log2MinLumaTbSizeMinus2;
  Params->log2_diff_max_min_transform_block_size = (UCHAR)Sps->Log2DiffMaxMinLumaTbSize;
  Params->max_transform_hierarchy_depth_inter = (UCHAR)Sps->MaxTransformHierarchyDepthInter;
  Params->max_transform_hierarchy_depth_intra = (UCHAR)Sps->MaxTransformHierarchyDepthIntra;
  Params->num_short_term_ref_pic_sets = (UCHAR)Sps->NumShortTermRps;
  Params->num_long_term_ref_pics_sps = (UCHAR)Sps->NumLongTermSps;
  Params->num_ref_idx_l0_default_active_minus1 = (UCHAR)Pps->NumRefIdxL0DefaultActiveMinus1;
  Params->num_ref_idx_l1_default_active_minus1 = (UCHAR)Pps->NumRefIdxL1DefaultActiveMinus1;
  Params->init_qp_minus26 = (CHAR)Pps->InitQpMinus26;
  Params->wNumBitsForShortTermRPSInSlice = (USHORT)Slice->StRpsBits;
  if (Slice->InterRefPicSetPredictionFlag != 0u) {
    Params->ucNumDeltaPocsOfRefRpsIdx = (UCHAR)Slice->NumDeltaRef;
  }
  Params->ReservedBits2 = 0u;

  Params->scaling_list_enabled_flag = Sps->ScalingListEnabled;
  Params->amp_enabled_flag = Sps->AmpEnabled;
  Params->sample_adaptive_offset_enabled_flag = Sps->SaoEnabled;
  Params->pcm_enabled_flag = Sps->PcmEnabled;
  Params->pcm_sample_bit_depth_luma_minus1 = Sps->PcmBitDepthLumaMinus1;
  Params->pcm_sample_bit_depth_chroma_minus1 = Sps->PcmBitDepthChromaMinus1;
  Params->log2_min_pcm_luma_coding_block_size_minus3 = Sps->Log2MinPcmCbSizeMinus3;
  Params->log2_diff_max_min_pcm_luma_coding_block_size = Sps->Log2DiffMaxMinPcmCbSize;
  Params->pcm_loop_filter_disabled_flag = Sps->PcmLoopFilterDisabled;
  Params->long_term_ref_pics_present_flag = Sps->LongTermPicsPresent;
  Params->sps_temporal_mvp_enabled_flag = Sps->TemporalMvpEnabled;
  Params->strong_intra_smoothing_enabled_flag = Sps->StrongIntraSmoothing;
  Params->dependent_slice_segments_enabled_flag = Pps->DependentSliceSegmentsEnabled;
  Params->output_flag_present_flag = Pps->OutputFlagPresent;
  Params->num_extra_slice_header_bits = Pps->NumExtraSliceHeaderBits;
  Params->sign_data_hiding_enabled_flag = Pps->SignDataHidingEnabled;
  Params->cabac_init_present_flag = Pps->CabacInitPresent;
  Params->ReservedBits3 = 0u;

  Params->constrained_intra_pred_flag = Pps->ConstrainedIntraPred;
  Params->transform_skip_enabled_flag = Pps->TransformSkipEnabled;
  Params->cu_qp_delta_enabled_flag = Pps->CuQpDeltaEnabled;
  Params->pps_slice_chroma_qp_offsets_present_flag = Pps->SliceChromaQpOffsetsPresent;
  Params->weighted_pred_flag = Pps->WeightedPred;
  Params->weighted_bipred_flag = Pps->WeightedBipred;
  Params->transquant_bypass_enabled_flag = Pps->TransquantBypassEnabled;
  Params->tiles_enabled_flag = Pps->TilesEnabled;
  Params->entropy_coding_sync_enabled_flag = Pps->EntropyCodingSyncEnabled;
  Params->uniform_spacing_flag = Pps->UniformSpacing;
  Params->loop_filter_across_tiles_enabled_flag =
      (Pps->TilesEnabled != 0u) ? Pps->LoopFilterAcrossTilesEnabled : 0u;
  Params->pps_loop_filter_across_slices_enabled_flag = Pps->LoopFilterAcrossSlicesEnabled;
  Params->deblocking_filter_override_enabled_flag = Pps->DeblockingFilterOverrideEnabled;
  Params->pps_deblocking_filter_disabled_flag = Pps->DeblockingFilterDisabled;
  Params->lists_modification_present_flag = Pps->ListsModificationPresent;
  Params->slice_segment_header_extension_present_flag = Pps->SliceSegmentHeaderExtensionPresent;
  Params->IrapPicFlag = Slice->IrapPicFlag;
  Params->IdrPicFlag = Slice->IdrPicFlag;
  Params->IntraPicFlag = Slice->IntraPicFlag;
  Params->pps_cb_qp_offset = (CHAR)Pps->CbQpOffset;
  Params->pps_cr_qp_offset = (CHAR)Pps->CrQpOffset;
  if (Pps->TilesEnabled != 0u) {
    Params->num_tile_columns_minus1 = (UCHAR)Pps->NumTileColumnsMinus1;
    Params->num_tile_rows_minus1 = (UCHAR)Pps->NumTileRowsMinus1;
    if (Pps->UniformSpacing == 0u) {
      for (I = 0u; I < 19u; I++) {
        Params->column_width_minus1[I] = (USHORT)Pps->ColumnWidthMinus1[I];
      }
      for (I = 0u; I < 21u; I++) {
        Params->row_height_minus1[I] = (USHORT)Pps->RowHeightMinus1[I];
      }
    }
  }
  Params->diff_cu_qp_delta_depth = (UCHAR)Pps->DiffCuQpDeltaDepth;
  Params->pps_beta_offset_div2 = (CHAR)Pps->BetaOffsetDiv2;
  Params->pps_tc_offset_div2 = (CHAR)Pps->TcOffsetDiv2;
  Params->log2_parallel_merge_level_minus2 = (UCHAR)Pps->Log2ParallelMergeLevelMinus2;
  Params->CurrPicOrderCntVal = CurrPoc;

  for (I = 0u; I < HPHE_MAX_REF_LIST; I++) {
    if (I < Set->RefListCount) {
      Params->RefPicList[I].Index7Bits = (UCHAR)(Set->RefList[I].Surface & 0x7Fu);
      Params->RefPicList[I].AssociatedFlag = (Set->RefList[I].LongTerm != 0u) ? 1u : 0u;
      Params->PicOrderCntValList[I] = Set->RefList[I].Poc;
    } else {
      Params->RefPicList[I].bPicEntry = 0xFFu;
      Params->PicOrderCntValList[I] = 0;
    }
  }
  Params->ReservedBits5 = 0u;
  for (I = 0u; I < HPHE_RPS_LIST; I++) {
    Params->RefPicSetStCurrBefore[I] = (UCHAR)Set->StCurrBefore[I];
    Params->RefPicSetStCurrAfter[I] = (UCHAR)Set->StCurrAfter[I];
    Params->RefPicSetLtCurr[I] = (UCHAR)Set->LtCurr[I];
  }
  Params->ReservedBits6 = 0u;
  Params->ReservedBits7 = 0u;
  Params->StatusReportFeedbackNumber = FeedbackNumber;
  return HPHE_OK;
}

/* DXVA_Qmatrix_HEVC：选表顺序与 HpheScalingSelect 相同；没有缩放表时整张清 0。 */
static inline void
HpheFillQmatrix (const HPHE_SPS *Sps, const HPHE_PPS *Pps, DXVA_Qmatrix_HEVC *Qmatrix)
{
  HPHE_SCALING Scratch;
  const HPHE_SCALING *Scl = HpheScalingSelect (Sps, Pps, &Scratch);

  memset (Qmatrix, 0, sizeof (*Qmatrix));
  if (Scl == NULL) {
    return;
  }
  memcpy (Qmatrix->ucScalingLists0, Scl->List4x4, sizeof (Qmatrix->ucScalingLists0));
  memcpy (Qmatrix->ucScalingLists1, Scl->List8x8, sizeof (Qmatrix->ucScalingLists1));
  memcpy (Qmatrix->ucScalingLists2, Scl->List16x16, sizeof (Qmatrix->ucScalingLists2));
  memcpy (Qmatrix->ucScalingLists3, Scl->List32x32, sizeof (Qmatrix->ucScalingLists3));
  memcpy (Qmatrix->ucScalingListDCCoefSizeID2, Scl->Dc16x16,
          sizeof (Qmatrix->ucScalingListDCCoefSizeID2));
  memcpy (Qmatrix->ucScalingListDCCoefSizeID3, Scl->Dc32x32,
          sizeof (Qmatrix->ucScalingListDCCoefSizeID3));
}

/*
 * 核对 DXVA_PicParams_HEVC 的语义（库的入口与探针都能用）：当前图的表面号、参考表的
 * 无效项、三个集合里的下标、色度取样与两个位深、集合个数与 tile 上限。复位用的保留位
 * 与 StatusReportFeedbackNumber 不参与核对。
 */
static inline int
HphePicParamsCheck (const DXVA_PicParams_HEVC *Params, HPHE_ERR *Err)
{
  uint32_t I;

  HpheErrClear (Err);
  if (HphePicEntryValid (Params->CurrPic.bPicEntry) == 0) {
    HpheErrSet (Err, HPHE_ERR_STATE, "CurrPic.bPicEntry", Params->CurrPic.bPicEntry);
    return HPHE_ERR_STATE;
  }
  if (Params->CurrPic.Index7Bits >= HPHE_SURFACE_POOL) {
    HpheErrSet (Err, HPHE_ERR_RANGE, "CurrPic.Index7Bits", Params->CurrPic.Index7Bits);
    return HPHE_ERR_RANGE;
  }
  if ((Params->bit_depth_luma_minus8 != Params->bit_depth_chroma_minus8) ||
      ((Params->bit_depth_luma_minus8 != 0u) && (Params->bit_depth_luma_minus8 != 2u))) {
    if (Params->bit_depth_luma_minus8 != Params->bit_depth_chroma_minus8) {
      HpheErrSet (Err, HPHE_ERR_UNSUPPORTED, "bit_depth_chroma_minus8",
                  Params->bit_depth_chroma_minus8);
    } else {
      HpheErrSet (Err, HPHE_ERR_UNSUPPORTED, "bit_depth_luma_minus8",
                  Params->bit_depth_luma_minus8);
    }
    return HPHE_ERR_UNSUPPORTED;
  }
  if (Params->num_short_term_ref_pic_sets > HPHE_MAX_RPS) {
    HpheErrSet (Err, HPHE_ERR_RANGE, "num_short_term_ref_pic_sets",
                Params->num_short_term_ref_pic_sets);
    return HPHE_ERR_RANGE;
  }
  if (Params->num_long_term_ref_pics_sps > HPHE_MAX_LT_SPS) {
    HpheErrSet (Err, HPHE_ERR_RANGE, "num_long_term_ref_pics_sps",
                Params->num_long_term_ref_pics_sps);
    return HPHE_ERR_RANGE;
  }
  if (Params->num_tile_columns_minus1 >= HPHE_MAX_TILE_COLS) {
    HpheErrSet (Err, HPHE_ERR_RANGE, "num_tile_columns_minus1",
                Params->num_tile_columns_minus1);
    return HPHE_ERR_RANGE;
  }
  if (Params->num_tile_rows_minus1 >= HPHE_MAX_TILE_ROWS) {
    HpheErrSet (Err, HPHE_ERR_RANGE, "num_tile_rows_minus1", Params->num_tile_rows_minus1);
    return HPHE_ERR_RANGE;
  }
  for (I = 0u; I < HPHE_MAX_REF_LIST; I++) {
    uint8_t Entry = Params->RefPicList[I].bPicEntry;

    if (Entry == 0x7Fu) {
      HpheErrSet (Err, HPHE_ERR_SYNTAX, "RefPicList entry", 0x7Fu);
      return HPHE_ERR_SYNTAX;
    }
    if ((Entry != 0xFFu) && (Params->RefPicList[I].Index7Bits >= HPHE_SURFACE_POOL)) {
      HpheErrSet (Err, HPHE_ERR_RANGE, "RefPicList.Index7Bits",
                  Params->RefPicList[I].Index7Bits);
      return HPHE_ERR_RANGE;
    }
  }
  for (I = 0u; I < HPHE_RPS_LIST; I++) {
    uint32_t Idx;

    Idx = Params->RefPicSetStCurrBefore[I];
    if ((Idx != 0xFFu) && ((Idx >= HPHE_MAX_REF_LIST) ||
        (HphePicEntryValid (Params->RefPicList[Idx].bPicEntry) == 0))) {
      HpheErrSet (Err, HPHE_ERR_STATE, "RefPicSetStCurrBefore", Idx);
      return HPHE_ERR_STATE;
    }
    Idx = Params->RefPicSetStCurrAfter[I];
    if ((Idx != 0xFFu) && ((Idx >= HPHE_MAX_REF_LIST) ||
        (HphePicEntryValid (Params->RefPicList[Idx].bPicEntry) == 0))) {
      HpheErrSet (Err, HPHE_ERR_STATE, "RefPicSetStCurrAfter", Idx);
      return HPHE_ERR_STATE;
    }
    Idx = Params->RefPicSetLtCurr[I];
    if ((Idx != 0xFFu) && ((Idx >= HPHE_MAX_REF_LIST) ||
        (HphePicEntryValid (Params->RefPicList[Idx].bPicEntry) == 0))) {
      HpheErrSet (Err, HPHE_ERR_STATE, "RefPicSetLtCurr", Idx);
      return HPHE_ERR_STATE;
    }
  }
  return HPHE_OK;
}

/*
 * 核对片控制数组：片数 1～600；每片的 wBadSliceChopping 须为 0；片表按位置排好之后
 * 从 0 起首尾相接、恰好覆盖整段码流（有空隙或重叠、片外有字节都拒绝）。
 */
static inline int
HpheSliceControlCheck (const DXVA_Slice_HEVC_Short *Slices, uint32_t Count,
                       size_t StreamBytes, HPHE_ERR *Err)
{
  uint64_t End = 0u;
  uint32_t I;

  HpheErrClear (Err);
  if (Count == 0u) {
    HpheErrSet (Err, HPHE_ERR_SYNTAX, "slice count", 0u);
    return HPHE_ERR_SYNTAX;
  }
  if (Count > HPHE_MAX_SLICES) {
    HpheErrSet (Err, HPHE_ERR_RANGE, "slice count", Count);
    return HPHE_ERR_RANGE;
  }
  for (I = 0u; I < Count; I++) {
    uint64_t Start = Slices[I].BSNALunitDataLocation;
    uint64_t Bytes = Slices[I].SliceBytesInBuffer;

    if (Slices[I].wBadSliceChopping != 0u) {
      HpheErrSet (Err, HPHE_ERR_UNSUPPORTED, "wBadSliceChopping",
                  Slices[I].wBadSliceChopping);
      return HPHE_ERR_UNSUPPORTED;
    }
    if (Bytes < 3u) {
      HpheErrSet (Err, HPHE_ERR_SYNTAX, "SliceBytesInBuffer", (uint32_t)Bytes);
      return HPHE_ERR_SYNTAX;
    }
    if (I == 0u) {
      if (Start != 0u) {
        HpheErrSet (Err, HPHE_ERR_SYNTAX, "BSNALunitDataLocation", (uint32_t)Start);
        return HPHE_ERR_SYNTAX;
      }
    } else if (Start > End) {
      HpheErrSet (Err, HPHE_ERR_SYNTAX, "BSNALunitDataLocation", (uint32_t)Start);
      return HPHE_ERR_SYNTAX;
    } else if (Start < End) {
      HpheErrSet (Err, HPHE_ERR_SYNTAX, "BSNALunitDataLocation", (uint32_t)Start);
      return HPHE_ERR_SYNTAX;
    }
    End = Start + Bytes;
  }
  if (End != (uint64_t)StreamBytes) {
    HpheErrSet (Err, HPHE_ERR_SYNTAX, "SliceBytesInBuffer", (uint32_t)End);
    return HPHE_ERR_SYNTAX;
  }
  return HPHE_OK;
}

/*
 * 一帧的码流：把这帧的 Count 个片段 NAL 从整段码流取出，每个换成三字节起始码
 * 00 00 01 加 NAL 头与载荷，首尾相接，排进 Out；片表的 BSNALunitDataLocation 是新
 * 缓冲里的偏移、SliceBytesInBuffer 含三字节起始码，wBadSliceChopping 为 0。NAL 类型
 * 只收 0～9 与 16～21（片段），片之间有空隙或重叠时拒绝。
 */
static inline int
HphePackSlices (const uint8_t *Stream, size_t StreamBytes, const HPHE_NAL *Nals,
                uint32_t Count, uint8_t *Out, size_t OutCap, DXVA_Slice_HEVC_Short *Slices,
                uint32_t SliceCap, size_t *OutBytes, HPHE_ERR *Err)
{
  size_t   Pos = 0u;
  uint32_t I;

  HpheErrClear (Err);
  if ((Nals == NULL) || (Out == NULL) || (Slices == NULL)) {
    HpheErrSet (Err, HPHE_ERR_SYNTAX, "slice", 0u);
    return HPHE_ERR_SYNTAX;
  }
  if (Count == 0u) {
    HpheErrSet (Err, HPHE_ERR_SYNTAX, "slice count", 0u);
    return HPHE_ERR_SYNTAX;
  }
  if (Count > HPHE_MAX_SLICES) {
    HpheErrSet (Err, HPHE_ERR_RANGE, "slice count", Count);
    return HPHE_ERR_RANGE;
  }
  if ((SliceCap < Count) || (OutCap < 3u)) {
    HpheErrSet (Err, HPHE_ERR_SMALL, "slice buffer", Count);
    return HPHE_ERR_SMALL;
  }
  for (I = 0u; I < Count; I++) {
    size_t NalBytes;

    if ((Nals[I].Type > 9u) && ((Nals[I].Type < 16u) || (Nals[I].Type > 21u))) {
      HpheErrSet (Err, HPHE_ERR_SYNTAX, "nal_unit_type", Nals[I].Type);
      return HPHE_ERR_SYNTAX;
    }
    if ((Nals[I].Header < Nals[I].StartCode) || (Nals[I].End > StreamBytes) ||
        ((Nals[I].End - Nals[I].Header) < 3u)) {
      HpheErrSet (Err, HPHE_ERR_SYNTAX, "nal_unit", (uint32_t)Nals[I].Header);
      return HPHE_ERR_SYNTAX;
    }
    if (I > 0u) {
      if (Nals[I].StartCode > Nals[I - 1u].End) {
        HpheErrSet (Err, HPHE_ERR_SYNTAX, "gap between slices", (uint32_t)Nals[I].StartCode);
        return HPHE_ERR_SYNTAX;
      }
      if (Nals[I].StartCode < Nals[I - 1u].End) {
        HpheErrSet (Err, HPHE_ERR_SYNTAX, "overlap between slices", (uint32_t)Nals[I].StartCode);
        return HPHE_ERR_SYNTAX;
      }
    }
    NalBytes = Nals[I].End - Nals[I].Header;
    if ((Pos + 3u + NalBytes) > OutCap) {
      HpheErrSet (Err, HPHE_ERR_SMALL, "frame buffer", (uint32_t)(Pos + 3u + NalBytes));
      return HPHE_ERR_SMALL;
    }
    Out[Pos] = 0u;
    Out[Pos + 1u] = 0u;
    Out[Pos + 2u] = 1u;
    memcpy (Out + Pos + 3u, Stream + Nals[I].Header, NalBytes);
    Slices[I].BSNALunitDataLocation = (UINT)Pos;
    Slices[I].SliceBytesInBuffer = (UINT)(3u + NalBytes);
    Slices[I].wBadSliceChopping = 0u;
    Pos += 3u + NalBytes;
  }
  if (OutBytes != NULL) {
    *OutBytes = Pos;
  }
  return HPHE_OK;
}

#endif /* VDECPROBE_HEVC_H */
