/*
 * gpu-win/mesa/tests/vdecprobe/vdecprobe_h264.h：解码探针的 H.264 解析（纯逻辑，第一部分）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 本文件只做不依赖设备的工作：按 Annex B 切 NAL、去防竞争字节、读指数哥伦布码、解析
 * 序列参数集（SPS）与图像参数集（PPS），包括 VUI 的跳过、帧裁剪与缩放表。片头、POC、
 * DPB 与 DXVA 结构的填写，以及按 DXVA 约定把一帧的片排成这一帧的码流缓冲，放在后续部分，
 * 仍在本文件里。
 *
 * 取值与语法按 Rec. ITU-T H.264 第 7.3.2.1、7.3.2.2、7.4.2.1、7.4.2.2 与 Annex E.1.1；DPB 的大小按
 * 第 A.3.1 节与表 A-1 由 SPS 的 level_idc 与图像尺寸推出。片头的参考标记命令按第 7.3.3.3 节读全，
 * 存在 VPH_MARKING 里。
 *
 * 缩放表的 16/64 个值按码流里的次序（逆之字形扫描前的列表次序）原样保存。SPS 的
 * seq_scaling_matrix_present_flag 为 0 时全表按 Flat_4x4_16、Flat_8x8_16 推断；为 1 时
 * 没写出的表按 Table 7-2 的回退规则集 A 推出。PPS 的 pic_scaling_matrix_present_flag 为 0
 * 时逐项等于 SPS 表；为 1 时没写出的表按回退规则集 B 推出。缺省表取 Table 7-2、7-3、7-4。
 *
 * 本文件只有纯函数，不调系统接口，不分配内存；缓冲由调用方给出。探针与单测两处以
 * /W4 /WX 编译，函数写成 static inline 以免未用到时报未使用函数。
 */

#ifndef VDECPROBE_H264_H
#define VDECPROBE_H264_H

#include <windows.h>
#include <dxva.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

enum {
  VPH_OK          = 0,
  VPH_ERR_TRUNC   = 1, /* 比特流在语法元素中间结束 */
  VPH_ERR_SYNTAX  = 2, /* 语法元素取值不合法 */
  VPH_ERR_SMALL   = 3, /* 输出缓冲不足 */
  VPH_ERR_RANGE   = 4, /* 推导出的尺寸等超出范围 */
  VPH_ERR_UNSUPPORTED = 5, /* 码流用了本文件不处理的语法（FMO、4:2:2 与 4:4:4 等） */
  VPH_ERR_MMCO    = 6, /* 参考标记用了 MMCO；片头停止解析，原因在 VPH_SLICE 的 Mmco */
  VPH_ERR_STATE   = 7, /* DPB 状态与片头不一致，例如参考图像无法移出 */
  VPH_ERR_GAP     = 8  /* frame_num 跳号，而 gaps_in_frame_num_value_allowed_flag 为 0 */
};

/* 缩放表与 POC 循环的最大项数。POC 循环的项数在规范里的上限是 255，这里留到 256。 */
#define VPH_MAX_POC_CYCLE 256u

/* 位读取器。Data 是已去掉防竞争字节的 RBSP，BitPos 是下一个要读的位。 */
typedef struct {
  const uint8_t *Data;
  size_t         Bytes;
  size_t         BitPos;
  int            Err;
} VPH_BITS;

static inline void
VphBitsInit (VPH_BITS *R, const uint8_t *Data, size_t Bytes)
{
  R->Data   = Data;
  R->Bytes  = Bytes;
  R->BitPos = 0;
  R->Err    = VPH_OK;
}

/* 读 Count 位，高位在前。Count 不超过 32。出错时置 Err 并返回 0。 */
static inline uint32_t
VphReadBits (VPH_BITS *R, unsigned Count)
{
  uint32_t Value = 0;
  unsigned I;

  if (R->Err != VPH_OK) {
    return 0;
  }
  if (Count > 32u) {
    R->Err = VPH_ERR_SYNTAX;
    return 0;
  }
  if ((R->BitPos + Count) > (R->Bytes * 8u)) {
    R->Err = VPH_ERR_TRUNC;
    return 0;
  }
  for (I = 0; I < Count; I++) {
    size_t Pos = R->BitPos + I;
    Value = (Value << 1) | ((uint32_t)((R->Data[Pos >> 3] >> (7u - (unsigned)(Pos & 7u))) & 1u));
  }
  R->BitPos += Count;
  return Value;
}

/* 无符号指数哥伦布 ue(v)。 */
static inline uint32_t
VphReadUe (VPH_BITS *R)
{
  unsigned Zeros = 0;
  uint64_t Value;

  while (VphReadBits (R, 1) == 0u) {
    if (R->Err != VPH_OK) {
      return 0;
    }
    Zeros++;
    if (Zeros > 31u) {
      R->Err = VPH_ERR_SYNTAX;
      return 0;
    }
  }
  if (R->Err != VPH_OK) {
    return 0;
  }
  Value = ((1ull << Zeros) - 1ull) + (uint64_t)VphReadBits (R, Zeros);
  if (Value > 0xFFFFFFFFull) {
    R->Err = VPH_ERR_SYNTAX;
    return 0;
  }
  return (uint32_t)Value;
}

/* 有符号指数哥伦布 se(v)。 */
static inline int32_t
VphReadSe (VPH_BITS *R)
{
  uint32_t Code = VphReadUe (R);
  int64_t  Value;

  if (R->Err != VPH_OK) {
    return 0;
  }
  if ((Code & 1u) != 0u) {
    Value = ((int64_t)Code + 1) / 2;
  } else {
    Value = -((int64_t)Code / 2);
  }
  if ((Value > 0x7FFFFFFFll) || (Value < -0x80000000ll)) {
    R->Err = VPH_ERR_SYNTAX;
    return 0;
  }
  return (int32_t)Value;
}

/*
 * more_rbsp_data()：RBSP 里最后一个为 1 的位是 rbsp_stop_one_bit，位读取位置在它之前
 * 时还有数据。用于 PPS 末尾的 transform_8x8_mode_flag 一组语法元素是否存在。
 */
static inline int
VphMoreRbspData (const VPH_BITS *R)
{
  size_t   Last = R->Bytes;
  uint8_t  Byte;
  unsigned Bit = 0;
  size_t   Stop;

  while ((Last > 0u) && (R->Data[Last - 1u] == 0u)) {
    Last--;
  }
  if (Last == 0u) {
    return 0;
  }
  Byte = R->Data[Last - 1u];
  while (((Byte >> Bit) & 1u) == 0u) {
    Bit++;
  }
  Stop = ((Last - 1u) * 8u) + (7u - Bit);
  return (R->BitPos < Stop) ? 1 : 0;
}

/* 核对 RBSP 末尾只剩 rbsp_trailing_bits，并吃掉它们。 */
static inline int
VphCheckTrailingBits (VPH_BITS *R)
{
  if (R->Err != VPH_OK) {
    return R->Err;
  }
  if (VphMoreRbspData (R) != 0) {
    R->Err = VPH_ERR_SYNTAX;
    return R->Err;
  }
  if (VphReadBits (R, 1) != 1u) {
    R->Err = VPH_ERR_SYNTAX;
    return R->Err;
  }
  while (R->BitPos < (R->Bytes * 8u)) {
    if (VphReadBits (R, 1) != 0u) {
      R->Err = VPH_ERR_SYNTAX;
      return R->Err;
    }
  }
  return VPH_OK;
}

/* ---- NAL 切分与去防竞争字节 ------------------------------------------------------------------------------------ */

/*
 * 一个 NAL 在原始字节流里的位置。StartCode 是起始码第一个字节（00 00 01 或 00 00 00 01）；
 * Header 是 NAL 头字节；Payload 是头之后第一个字节；End 是下一个起始码或数据末尾。
 */
typedef struct {
  size_t StartCode;
  size_t Header;
  size_t Payload;
  size_t End;
} VPH_NAL;

/* 从 From 起找起始码。找到时返回 1 并写 At；没有时返回 0。 */
static inline int
VphFindStartCode (const uint8_t *Data, size_t Bytes, size_t From, size_t *At)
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

/*
 * 从 *Pos 起取下一个 NAL。返回 1 表示取到，0 表示没有更多起始码。起始码之前的填充字节
 * 与起始码末尾之外的零字节不进入 Payload；数据末尾之后的零字节留在 End 之前，由 RBSP
 * 读取忽略。
 */
static inline int
VphNextNal (const uint8_t *Data, size_t Bytes, size_t *Pos, VPH_NAL *Nal)
{
  size_t Start;
  size_t Header;
  size_t Next;

  if (VphFindStartCode (Data, Bytes, *Pos, &Start) == 0) {
    return 0;
  }
  Header = Start + ((Data[Start + 2u] == 1u) ? 3u : 4u);
  if (Header >= Bytes) {
    return 0;
  }
  if (VphFindStartCode (Data, Bytes, Header + 1u, &Next) == 0) {
    Next = Bytes;
  }
  Nal->StartCode = Start;
  Nal->Header    = Header;
  Nal->Payload   = Header + 1u;
  Nal->End       = Next;
  *Pos           = Next;
  return 1;
}

/*
 * 去掉防竞争字节：两个 0x00 之后的 0x03 丢掉。Dst 的容量必须不小于 Bytes，去掉字节后
 * 的长度只会更短；OutBytes 给出实际长度。容量不够时返回 VPH_ERR_SMALL。
 */
static inline int
VphUnescape (const uint8_t *Src, size_t Bytes, uint8_t *Dst, size_t Cap, size_t *OutBytes)
{
  size_t   I;
  size_t   Out = 0;
  unsigned Zeros = 0;

  for (I = 0; I < Bytes; I++) {
    uint8_t B = Src[I];

    if ((Zeros >= 2u) && (B == 0x03u)) {
      Zeros = 0;
      continue;
    }
    if (Out >= Cap) {
      return VPH_ERR_SMALL;
    }
    Dst[Out] = B;
    Out++;
    if (B == 0u) {
      Zeros++;
    } else {
      Zeros = 0;
    }
  }
  if (OutBytes != NULL) {
    *OutBytes = Out;
  }
  return VPH_OK;
}

/* ---- 缩放表的缺省表与回退规则 ---------------------------------------------------------------------------------- */

/* Table 7-3 与 7-4 的缺省表，按码流里的列表次序（之字形扫描之前）存放。 */
static const uint8_t VphDefault4x4Intra[16] = {
  6, 13, 13, 20, 20, 20, 28, 28, 28, 28, 32, 32, 32, 37, 37, 42,
};

static const uint8_t VphDefault4x4Inter[16] = {
  10, 14, 14, 20, 20, 20, 24, 24, 24, 24, 27, 27, 27, 30, 30, 34,
};

static const uint8_t VphDefault8x8Intra[64] = {
  6,  10, 10, 13, 11, 13, 16, 16, 16, 16, 18, 18, 18, 18, 18, 23,
  23, 23, 23, 23, 23, 25, 25, 25, 25, 25, 25, 25, 27, 27, 27, 27,
  27, 27, 27, 27, 29, 29, 29, 29, 29, 29, 29, 31, 31, 31, 31, 31,
  31, 33, 33, 33, 33, 33, 36, 36, 36, 36, 38, 38, 38, 40, 40, 42,
};

static const uint8_t VphDefault8x8Inter[64] = {
  9,  13, 13, 15, 13, 15, 17, 17, 17, 17, 19, 19, 19, 19, 19, 21,
  21, 21, 21, 21, 21, 22, 22, 22, 22, 22, 22, 22, 24, 24, 24, 24,
  24, 24, 24, 24, 25, 25, 25, 25, 25, 25, 25, 27, 27, 27, 27, 27,
  27, 28, 28, 28, 28, 28, 30, 30, 30, 30, 32, 32, 32, 33, 33, 35,
};

/* 索引对应的缺省列表：4x4 的 0～2 用 Intra、3～5 用 Inter；8x8 的偶数为 Intra、奇数为 Inter。 */
static inline const uint8_t *
VphDefaultScalingList (uint32_t Index)
{
  if (Index < 6u) {
    return (Index < 3u) ? VphDefault4x4Intra : VphDefault4x4Inter;
  }
  return ((Index & 1u) == 0u) ? VphDefault8x8Intra : VphDefault8x8Inter;
}

/*
 * scaling_list()。Size 是 16 或 64；DefaultList 是该项在缺省矩阵时的列表。列表按码流
 * 次序写入 Out。j 为 0 且 nextScale 为 0 时整张表换成缺省表，后面不再有 delta_scale。
 */
static inline int
VphReadScalingList (VPH_BITS *R, unsigned Size, const uint8_t *DefaultList, uint8_t *Out)
{
  int      LastScale = 8;
  int      NextScale = 8;
  unsigned J;

  for (J = 0; J < Size; J++) {
    if (NextScale != 0) {
      int32_t Delta = VphReadSe (R);
      if (R->Err != VPH_OK) {
        return R->Err;
      }
      if ((Delta < -128) || (Delta > 127)) {
        R->Err = VPH_ERR_SYNTAX;
        return R->Err;
      }
      NextScale = (LastScale + (int)Delta + 256) % 256;
      if ((J == 0u) && (NextScale == 0)) {
        memcpy (Out, DefaultList, Size);
        return VPH_OK;
      }
    }
    Out[J]   = (uint8_t)((NextScale == 0) ? LastScale : NextScale);
    LastScale = (int)Out[J];
  }
  return R->Err;
}

/* ---- 序列参数集 ------------------------------------------------------------------------------------------------ */

typedef struct {
  uint32_t ProfileIdc;
  uint32_t ConstraintFlags; /* constraint_set0～5 与两个保留位 */
  uint32_t LevelIdc;
  uint32_t SpsId;

  uint32_t ChromaFormatIdc;
  uint32_t SeparateColourPlaneFlag;
  uint32_t BitDepthLumaMinus8;
  uint32_t BitDepthChromaMinus8;
  uint32_t QpprimeYZeroTransformBypassFlag;
  uint32_t ScalingMatrixPresent;
  /* 按码流次序的 6 张 4x4 与最多 6 张 8x8 列表 */
  uint8_t  ScalingList4x4[6][16];
  uint8_t  ScalingList8x8[6][64];

  uint32_t Log2MaxFrameNumMinus4;
  uint32_t PicOrderCntType;
  uint32_t Log2MaxPicOrderCntLsbMinus4;
  uint32_t DeltaPicOrderAlwaysZeroFlag;
  int32_t  OffsetForNonRefPic;
  int32_t  OffsetForTopToBottomField;
  uint32_t NumRefFramesInPicOrderCntCycle;
  int32_t  OffsetForRefFrame[VPH_MAX_POC_CYCLE];

  uint32_t MaxNumRefFrames;
  uint32_t GapsInFrameNumValueAllowedFlag;
  uint32_t PicWidthInMbs;
  uint32_t PicHeightInMapUnits;
  uint32_t FrameMbsOnlyFlag;
  uint32_t MbAdaptiveFrameFieldFlag;
  uint32_t Direct8x8InferenceFlag;

  uint32_t FrameCroppingFlag;
  uint32_t FrameCropLeftOffset;
  uint32_t FrameCropRightOffset;
  uint32_t FrameCropTopOffset;
  uint32_t FrameCropBottomOffset;
  uint32_t CropUnitX;
  uint32_t CropUnitY;

  uint32_t FrameHeightInMbs;
  uint32_t Width;  /* 裁剪后的亮度宽度 */
  uint32_t Height; /* 裁剪后的亮度高度 */

  uint32_t VuiPresent;
  uint32_t ConstraintSet3Flag;        /* constraint_set3_flag；level_idc 为 11 时区分 level 1b 与 1.1 */
  uint32_t BitstreamRestrictionFlag;  /* VUI 的 bitstream_restriction_flag；VUI 读不全时为 0 */
  uint32_t MaxNumReorderFrames;       /* bitstream_restriction 里的 max_num_reorder_frames；没有时为 0 */
  uint32_t MaxDecFrameBuffering;      /* bitstream_restriction 里的 max_dec_frame_buffering；没有时为 0 */
} VPH_SPS;

/* profile_idc 的取值是否带 chroma_format_idc、位深与 seq_scaling_matrix_present_flag。 */
static inline int
VphProfileHasHighSyntax (uint32_t ProfileIdc)
{
  switch (ProfileIdc) {
    case 44u:
    case 83u:
    case 86u:
    case 100u:
    case 110u:
    case 118u:
    case 122u:
    case 128u:
    case 134u:
    case 135u:
    case 138u:
    case 139u:
    case 244u:
      return 1;
    default:
      return 0;
  }
}

/*
 * 本驱动收的色度格式与位深：色度 4:2:0 与单色 4:0:0、位深 8 位与 10 位，单色只有 8 位。与库的
 * 拒绝表逐项相同（vcodec_h264_pps.c 的 vcodec_h264_spspps_write：chroma_format_idc 大于 1 回
 * REJ_CHROMA，亮度位深不是 0 或 2 回 REJ_LUMA_DEPTH，两个位深不同回 REJ_CHROMA_DEPTH，单色而
 * 位深不是 8 回 REJ_LUMA_DEPTH）。FMO 与片组另由 PPS 判，不在这里。
 *   - 单色：手册表 5-4 把 YCbCr 4:0:0 (monochrome) 列为 H.264 解码器的输出格式之一，MPP 按
 *     MPP_FMT_YUV400 出帧（h264d_init.c 的 dpb_mark_malloc）、把 chroma_format_idc 写进 SPS 格
 *     （hal_h264d_vdpu34x.c 的 prepare_spspps）
 *     [手册: ext-src/rk3588-trm/text/part1-ch05-vpu.txt 的 H.264 解码器特性一节与表 5-4]；
 *   - 10 位：同表的剖面 Main10，MPP 按 MPP_FMT_YUV420SP_10BIT 出帧、位深写进同一个 SPS 格
 *     [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c 的 prepare_spspps、
 *      ext-src/rockchip-mpp/mpp/codec/dec/h264/h264d_init.c 的 dpb_mark_malloc]。
 * 4:2:2 与 4:4:4 不收：本库按 4:2:0 的紧凑 10 位与 NV12 出表面，4:2:2 的色度行数是亮度的一半
 * 而不是四分之一，写表与布局都还没有这一支。单色的 10 位也不收：H.264 7.3.2.1.1 只在 66、77、
 * 88、100 四个剖面允许 chroma_format_idc 为 0 而 Main10 是 110，一致性集里没有这样的码流。
 */
static inline int
VphFormatSupported (const VPH_SPS *Sps)
{
  if ((Sps->ChromaFormatIdc != 0u) && (Sps->ChromaFormatIdc != 1u)) {
    return 0;
  }
  if ((Sps->BitDepthLumaMinus8 != 0u) && (Sps->BitDepthLumaMinus8 != 2u)) {
    return 0;
  }
  if (Sps->BitDepthChromaMinus8 != Sps->BitDepthLumaMinus8) {
    return 0;
  }
  if ((Sps->ChromaFormatIdc == 0u) && (Sps->BitDepthLumaMinus8 != 0u)) {
    return 0;
  }
  return 1;
}

/* Table 7-2 的回退规则集 A：SPS 里没有写出的列表按序号推出。 */
static inline void
VphSpsScalingFallback (VPH_SPS *Sps, uint32_t Index)
{
  if (Index < 6u) {
    switch (Index) {
      case 0u:
        memcpy (Sps->ScalingList4x4[0], VphDefault4x4Intra, 16u);
        break;
      case 1u:
        memcpy (Sps->ScalingList4x4[1], Sps->ScalingList4x4[0], 16u);
        break;
      case 2u:
        memcpy (Sps->ScalingList4x4[2], Sps->ScalingList4x4[1], 16u);
        break;
      case 3u:
        memcpy (Sps->ScalingList4x4[3], VphDefault4x4Inter, 16u);
        break;
      case 4u:
        memcpy (Sps->ScalingList4x4[4], Sps->ScalingList4x4[3], 16u);
        break;
      default:
        memcpy (Sps->ScalingList4x4[5], Sps->ScalingList4x4[4], 16u);
        break;
    }
    return;
  }
  if (Index == 6u) {
    memcpy (Sps->ScalingList8x8[0], VphDefault8x8Intra, 64u);
  } else if (Index == 7u) {
    memcpy (Sps->ScalingList8x8[1], VphDefault8x8Inter, 64u);
  } else {
    memcpy (Sps->ScalingList8x8[Index - 6u], Sps->ScalingList8x8[Index - 8u], 64u);
  }
}

/* HRD 参数的跳过（Annex E.1.1 的 hrd_parameters()）。只读掉，不保存。 */
static inline int
VphSkipHrd (VPH_BITS *R)
{
  uint32_t Cpb;
  uint32_t I;

  Cpb = VphReadUe (R);
  if (R->Err != VPH_OK) {
    return R->Err;
  }
  if (Cpb > 31u) {
    R->Err = VPH_ERR_SYNTAX;
    return R->Err;
  }
  (void)VphReadBits (R, 4); /* bit_rate_scale */
  (void)VphReadBits (R, 4); /* cpb_size_scale */
  for (I = 0; (I <= Cpb) && (R->Err == VPH_OK); I++) {
    (void)VphReadUe (R);    /* bit_rate_value_minus1 */
    (void)VphReadUe (R);    /* cpb_size_value_minus1 */
    (void)VphReadBits (R, 1); /* cbr_flag */
  }
  (void)VphReadBits (R, 5); /* initial_cpb_removal_delay_length_minus1 */
  (void)VphReadBits (R, 5); /* cpb_removal_delay_length_minus1 */
  (void)VphReadBits (R, 5); /* dpb_output_delay_length_minus1 */
  (void)VphReadBits (R, 5); /* time_offset_length */
  return R->Err;
}

/*
 * VUI 的读完（Annex E.1.1）。除 bitstream_restriction 的三项（见下）写进 Sps 之外，其余只读掉、
 * 不保存。读到中途出错时返回码是读位错误；调用方按"没有 bitstream_restriction"处理。
 */
static inline int
VphSkipVui (VPH_BITS *R, VPH_SPS *Sps)
{
  uint32_t Flag;
  uint32_t NalHrd;
  uint32_t VclHrd;
  uint32_t I;

  Flag = VphReadBits (R, 1); /* aspect_ratio_info_present_flag */
  if (Flag != 0u) {
    uint32_t Idc = VphReadBits (R, 8);
    if ((Idc == 255u) && (R->Err == VPH_OK)) {
      (void)VphReadBits (R, 16); /* sar_width */
      (void)VphReadBits (R, 16); /* sar_height */
    }
  }
  Flag = VphReadBits (R, 1); /* overscan_info_present_flag */
  if (Flag != 0u) {
    (void)VphReadBits (R, 1); /* overscan_appropriate_flag */
  }
  Flag = VphReadBits (R, 1); /* video_signal_type_present_flag */
  if (Flag != 0u) {
    (void)VphReadBits (R, 3); /* video_format */
    (void)VphReadBits (R, 1); /* video_full_range_flag */
    Flag = VphReadBits (R, 1); /* colour_description_present_flag */
    if (Flag != 0u) {
      (void)VphReadBits (R, 8); /* colour_primaries */
      (void)VphReadBits (R, 8); /* transfer_characteristics */
      (void)VphReadBits (R, 8); /* matrix_coefficients */
    }
  }
  Flag = VphReadBits (R, 1); /* chroma_loc_info_present_flag */
  if (Flag != 0u) {
    (void)VphReadUe (R); /* chroma_sample_loc_type_top_field */
    (void)VphReadUe (R); /* chroma_sample_loc_type_bottom_field */
  }
  Flag = VphReadBits (R, 1); /* timing_info_present_flag */
  if (Flag != 0u) {
    (void)VphReadBits (R, 32); /* num_units_in_tick */
    (void)VphReadBits (R, 32); /* time_scale */
    (void)VphReadBits (R, 1);  /* fixed_frame_rate_flag */
  }
  NalHrd = VphReadBits (R, 1); /* nal_hrd_parameters_present_flag */
  if (NalHrd != 0u) {
    (void)VphSkipHrd (R);
  }
  VclHrd = VphReadBits (R, 1); /* vcl_hrd_parameters_present_flag */
  if (VclHrd != 0u) {
    (void)VphSkipHrd (R);
  }
  if ((NalHrd != 0u) || (VclHrd != 0u)) {
    (void)VphReadBits (R, 1); /* low_delay_hrd_flag */
  }
  (void)VphReadBits (R, 1); /* pic_struct_present_flag */
  Flag = VphReadBits (R, 1); /* bitstream_restriction_flag */
  if (Flag != 0u) {
    (void)VphReadBits (R, 1); /* motion_vectors_over_pic_boundaries_flag */
    for (I = 0; I < 4u; I++) {
      (void)VphReadUe (R); /* max_bytes_per_pic_denom、max_bits_per_mb_denom、两个 log2_max_mv_length */
    }
    Sps->MaxNumReorderFrames  = VphReadUe (R);
    Sps->MaxDecFrameBuffering = VphReadUe (R);
    if (R->Err == VPH_OK) {
      Sps->BitstreamRestrictionFlag = 1u;
    }
  }
  return R->Err;
}

/* 解析 seq_parameter_set_rbsp() 的数据部分；R 定位在第一个位。 */
static inline int
VphParseSps (VPH_BITS *R, VPH_SPS *Sps)
{
  uint32_t ProfileIdc;
  uint32_t Constraint;
  uint32_t LevelIdc;
  uint32_t I;
  uint32_t Count;
  uint32_t SubWidthC;
  uint32_t SubHeightC;

  memset (Sps, 0, sizeof (*Sps));

  ProfileIdc  = VphReadBits (R, 8);
  Constraint  = VphReadBits (R, 8);
  LevelIdc    = VphReadBits (R, 8);
  Sps->ProfileIdc    = ProfileIdc;
  Sps->ConstraintFlags = Constraint;
  Sps->ConstraintSet3Flag = ((Constraint & 0x10u) != 0u) ? 1u : 0u; /* 第二个字节从最高位数第 4 个标志 */
  Sps->LevelIdc      = LevelIdc;
  Sps->SpsId         = VphReadUe (R);
  if (R->Err != VPH_OK) {
    return R->Err;
  }
  if ((Sps->SpsId > 31u) || (LevelIdc == 0u)) {
    R->Err = VPH_ERR_SYNTAX;
    return R->Err;
  }

  /* 非高档的 profile 没有这些语法元素，推断值见 7.4.2.1.1。 */
  Sps->ChromaFormatIdc = 1u;
  if (VphProfileHasHighSyntax (ProfileIdc) != 0) {
    Sps->ChromaFormatIdc = VphReadUe (R);
    if (R->Err != VPH_OK) {
      return R->Err;
    }
    if (Sps->ChromaFormatIdc > 3u) {
      R->Err = VPH_ERR_SYNTAX;
      return R->Err;
    }
    if (Sps->ChromaFormatIdc == 3u) {
      Sps->SeparateColourPlaneFlag = VphReadBits (R, 1);
    }
    Sps->BitDepthLumaMinus8   = VphReadUe (R);
    Sps->BitDepthChromaMinus8 = VphReadUe (R);
    Sps->QpprimeYZeroTransformBypassFlag = VphReadBits (R, 1);
    Sps->ScalingMatrixPresent = VphReadBits (R, 1);
    if (R->Err != VPH_OK) {
      return R->Err;
    }
    if ((Sps->BitDepthLumaMinus8 > 6u) || (Sps->BitDepthChromaMinus8 > 6u)) {
      R->Err = VPH_ERR_SYNTAX;
      return R->Err;
    }
  }

  Count = (Sps->ChromaFormatIdc == 3u) ? 12u : 8u;
  if (Sps->ScalingMatrixPresent != 0u) {
    for (I = 0; I < Count; I++) {
      uint32_t Present = VphReadBits (R, 1);
      if (R->Err != VPH_OK) {
        return R->Err;
      }
      if (Present != 0u) {
        uint8_t *List = (I < 6u) ? Sps->ScalingList4x4[I] : Sps->ScalingList8x8[I - 6u];
        int Rc = VphReadScalingList (R, (I < 6u) ? 16u : 64u,
                                     VphDefaultScalingList (I), List);
        if (Rc != VPH_OK) {
          return Rc;
        }
      } else {
        VphSpsScalingFallback (Sps, I);
      }
    }
  } else {
    /* seq_scaling_matrix_present_flag 为 0 时全按 Flat_4x4_16、Flat_8x8_16 推断。 */
    for (I = 0; I < Count; I++) {
      if (I < 6u) {
        memset (Sps->ScalingList4x4[I], 16, 16u);
      } else {
        memset (Sps->ScalingList8x8[I - 6u], 16, 64u);
      }
    }
  }

  Sps->Log2MaxFrameNumMinus4 = VphReadUe (R);
  Sps->PicOrderCntType       = VphReadUe (R);
  if (R->Err != VPH_OK) {
    return R->Err;
  }
  if ((Sps->Log2MaxFrameNumMinus4 > 12u) || (Sps->PicOrderCntType > 2u)) {
    R->Err = VPH_ERR_SYNTAX;
    return R->Err;
  }
  if (Sps->PicOrderCntType == 0u) {
    Sps->Log2MaxPicOrderCntLsbMinus4 = VphReadUe (R);
    if (Sps->Log2MaxPicOrderCntLsbMinus4 > 12u) {
      R->Err = VPH_ERR_SYNTAX;
      return R->Err;
    }
  } else if (Sps->PicOrderCntType == 1u) {
    Sps->DeltaPicOrderAlwaysZeroFlag = VphReadBits (R, 1);
    Sps->OffsetForNonRefPic          = VphReadSe (R);
    Sps->OffsetForTopToBottomField   = VphReadSe (R);
    Sps->NumRefFramesInPicOrderCntCycle = VphReadUe (R);
    if (R->Err != VPH_OK) {
      return R->Err;
    }
    if (Sps->NumRefFramesInPicOrderCntCycle > 255u) {
      R->Err = VPH_ERR_SYNTAX;
      return R->Err;
    }
    for (I = 0; I < Sps->NumRefFramesInPicOrderCntCycle; I++) {
      Sps->OffsetForRefFrame[I] = VphReadSe (R);
    }
  }

  Sps->MaxNumRefFrames              = VphReadUe (R);
  Sps->GapsInFrameNumValueAllowedFlag = VphReadBits (R, 1);
  Sps->PicWidthInMbs                = VphReadUe (R) + 1u;
  Sps->PicHeightInMapUnits          = VphReadUe (R) + 1u;
  if (R->Err != VPH_OK) {
    return R->Err;
  }
  /* 上下限按规范的尺寸约束放宽，只防止下面的乘法溢出。 */
  if ((Sps->PicWidthInMbs > 65535u) || (Sps->PicHeightInMapUnits > 65535u)) {
    R->Err = VPH_ERR_RANGE;
    return R->Err;
  }
  Sps->FrameMbsOnlyFlag             = VphReadBits (R, 1);
  if (Sps->FrameMbsOnlyFlag == 0u) {
    Sps->MbAdaptiveFrameFieldFlag = VphReadBits (R, 1);
  }
  Sps->Direct8x8InferenceFlag = VphReadBits (R, 1);
  Sps->FrameCroppingFlag      = VphReadBits (R, 1);
  if (R->Err != VPH_OK) {
    return R->Err;
  }
  if (Sps->FrameMbsOnlyFlag == 0u) {
    if (Sps->Direct8x8InferenceFlag == 0u) {
      R->Err = VPH_ERR_SYNTAX;
      return R->Err;
    }
  }
  if (Sps->FrameCroppingFlag != 0u) {
    Sps->FrameCropLeftOffset   = VphReadUe (R);
    Sps->FrameCropRightOffset  = VphReadUe (R);
    Sps->FrameCropTopOffset    = VphReadUe (R);
    Sps->FrameCropBottomOffset = VphReadUe (R);
    if (R->Err != VPH_OK) {
      return R->Err;
    }
  }
  Sps->VuiPresent = VphReadBits (R, 1);
  if (Sps->VuiPresent != 0u) {
    int Rc = VphSkipVui (R, Sps);
    if (Rc != VPH_OK) {
      /* VUI 读不全时 bitstream_restriction 的三项按"没有"记，返回码与改动前相同。 */
      Sps->BitstreamRestrictionFlag = 0u;
      Sps->MaxNumReorderFrames      = 0u;
      Sps->MaxDecFrameBuffering     = 0u;
      return Rc;
    }
  }

  Sps->FrameHeightInMbs = (2u - Sps->FrameMbsOnlyFlag) * Sps->PicHeightInMapUnits;
  if (Sps->ChromaFormatIdc == 0u) {
    SubWidthC  = 1u;
    SubHeightC = 1u;
  } else if (Sps->ChromaFormatIdc == 1u) {
    SubWidthC  = 2u;
    SubHeightC = 2u;
  } else if (Sps->ChromaFormatIdc == 2u) {
    SubWidthC  = 2u;
    SubHeightC = 1u;
  } else {
    SubWidthC  = 1u;
    SubHeightC = 1u;
  }
  if (Sps->ChromaFormatIdc == 0u) {
    Sps->CropUnitX = 1u;
    Sps->CropUnitY = 2u - Sps->FrameMbsOnlyFlag;
  } else {
    Sps->CropUnitX = SubWidthC;
    Sps->CropUnitY = SubHeightC * (2u - Sps->FrameMbsOnlyFlag);
  }
  Sps->Width  = (Sps->PicWidthInMbs * 16u) -
                (Sps->CropUnitX * (Sps->FrameCropLeftOffset + Sps->FrameCropRightOffset));
  Sps->Height = (Sps->FrameHeightInMbs * 16u) -
                (Sps->CropUnitY * (Sps->FrameCropTopOffset + Sps->FrameCropBottomOffset));
  if ((Sps->Width == 0u) || (Sps->Height == 0u)) {
    R->Err = VPH_ERR_RANGE;
    return R->Err;
  }

  return VphCheckTrailingBits (R);
}

/* ---- DPB 的大小 -------------------------------------------------------------------------------------------------- */

/*
 * A.3.1 的 MaxDpbFrames 由 level_idc 与图像尺寸推出：
 * Min( MaxDpbMbs / ( PicWidthInMbs * FrameHeightInMbs ), 16 )，MaxDpbMbs 取表 A-1。level_idc 为 11 且
 * constraint_set3_flag 为 1、profile 又不是 High 一族时是 level 1b（396）；level_idc 为 9 是 High 一族
 * 写的 level 1b。SPS 带 bitstream_restriction 时两项改取 Max( 1, max_dec_frame_buffering )（E.2.1）。
 * 表里没有的 level_idc 取 16，并由 *UnknownLevel 报出，调用方据此写一行 INFO；UnknownLevel 可为 NULL。
 * 结果取 1～16：不小于 1 是因为 DPB 至少要存一张图像，不大于 16 是因为表面池是 16 块（VPH_MAX_DPB）。
 */
static inline uint32_t
VphDpbSizeFrames (const VPH_SPS *Sps, int *UnknownLevel)
{
  uint32_t Mbs;
  uint32_t Pixels;
  uint32_t Size;

  if (UnknownLevel != NULL) {
    *UnknownLevel = 0;
  }
  switch (Sps->LevelIdc) {
    case 9u:
    case 10u:
      Mbs = 396u;
      break;
    case 11u:
      if ((Sps->ConstraintSet3Flag != 0u) && (VphProfileHasHighSyntax (Sps->ProfileIdc) == 0)) {
        Mbs = 396u;
      } else {
        Mbs = 900u;
      }
      break;
    case 12u:
    case 13u:
    case 20u:
      Mbs = 2376u;
      break;
    case 21u:
      Mbs = 4752u;
      break;
    case 22u:
    case 30u:
      Mbs = 8100u;
      break;
    case 31u:
      Mbs = 18000u;
      break;
    case 32u:
      Mbs = 20480u;
      break;
    case 40u:
    case 41u:
      Mbs = 32768u;
      break;
    case 42u:
      Mbs = 34816u;
      break;
    case 50u:
      Mbs = 110400u;
      break;
    case 51u:
    case 52u:
      Mbs = 184320u;
      break;
    case 60u:
    case 61u:
    case 62u:
      Mbs = 696320u;
      break;
    default:
      if (UnknownLevel != NULL) {
        *UnknownLevel = 1;
      }
      return 16u;
  }
  Pixels = Sps->PicWidthInMbs * Sps->FrameHeightInMbs;
  if (Pixels == 0u) {
    return 1u; /* 参数集没有解析完；防零除 */
  }
  Size = Mbs / Pixels;
  if (Size < 1u) {
    Size = 1u;
  }
  if (Sps->BitstreamRestrictionFlag != 0u) {
    Size = (Sps->MaxDecFrameBuffering != 0u) ? Sps->MaxDecFrameBuffering : 1u;
  }
  if (Size > 16u) {
    Size = 16u;
  }
  return Size;
}

/* ---- 图像参数集 ------------------------------------------------------------------------------------------------ */

typedef struct {
  uint32_t PpsId;
  uint32_t SpsId;
  uint32_t EntropyCodingModeFlag;
  uint32_t BottomFieldPicOrderInFramePresentFlag;
  uint32_t NumSliceGroupsMinus1;
  uint32_t NumRefIdxL0DefaultActiveMinus1;
  uint32_t NumRefIdxL1DefaultActiveMinus1;
  uint32_t WeightedPredFlag;
  uint32_t WeightedBipredIdc;
  int32_t  PicInitQpMinus26;
  int32_t  PicInitQsMinus26;
  int32_t  ChromaQpIndexOffset;
  uint32_t DeblockingFilterControlPresentFlag;
  uint32_t ConstrainedIntraPredFlag;
  uint32_t RedundantPicCntPresentFlag;
  uint32_t Transform8x8ModeFlag;
  uint32_t PicScalingMatrixPresentFlag;
  uint8_t  ScalingList4x4[6][16];
  uint8_t  ScalingList8x8[6][64];
  int32_t  SecondChromaQpIndexOffset;
} VPH_PPS;

/* Table 7-2 的回退规则集 B：PPS 里没有写出的列表按序号推出。 */
static inline void
VphPpsScalingFallback (const VPH_SPS *Sps, VPH_PPS *Pps, uint32_t Index)
{
  if (Index < 6u) {
    switch (Index) {
      case 0u:
      case 3u:
        /* 序号 0、3 取序列级表；SPS 没有缩放矩阵时序列级表由缺省表推断。 */
        if (Sps->ScalingMatrixPresent != 0u) {
          memcpy (Pps->ScalingList4x4[Index], Sps->ScalingList4x4[Index], 16u);
        } else {
          memcpy (Pps->ScalingList4x4[Index], VphDefaultScalingList (Index), 16u);
        }
        break;
      case 1u:
      case 2u:
      case 4u:
      case 5u:
        /* 序号 1、2、4、5 取图像级前一项。 */
        memcpy (Pps->ScalingList4x4[Index], Pps->ScalingList4x4[Index - 1u], 16u);
        break;
      default:
        break;
    }
    return;
  }
  if ((Index == 6u) || (Index == 7u)) {
    /* 序号 6、7 取序列级表；SPS 没有缩放矩阵时同样由缺省表推断。 */
    if (Sps->ScalingMatrixPresent != 0u) {
      memcpy (Pps->ScalingList8x8[Index - 6u], Sps->ScalingList8x8[Index - 6u], 64u);
    } else {
      memcpy (Pps->ScalingList8x8[Index - 6u], VphDefaultScalingList (Index), 64u);
    }
  } else {
    /* 序号 8～11 取图像级前两项。 */
    memcpy (Pps->ScalingList8x8[Index - 6u], Pps->ScalingList8x8[Index - 8u], 64u);
  }
}

/*
 * pic_parameter_set_rbsp()。Sps 是同一 SPS，用于 4:2:0 的缩放表回退与 8x8 列表个数。
 *
 * FMO 的切片组语法（7.3.2.2）只跳读，不建组表：类型 0 读 run_length_minus1、类型 1 没有额外
 * 字段、类型 2 读两角、类型 3～5 读方向标志与变化率、类型 6 读组的块数与每块的组号。类型大于 6
 * 不合语法。num_slice_groups_minus1 不为 0 的码流由解码侧判为能力之外。
 */
static inline int
VphParsePps (VPH_BITS *R, const VPH_SPS *Sps, VPH_PPS *Pps)
{
  uint32_t I;
  uint32_t Count;
  uint32_t FullCount;

  memset (Pps, 0, sizeof (*Pps));

  Pps->PpsId = VphReadUe (R);
  Pps->SpsId = VphReadUe (R);
  Pps->EntropyCodingModeFlag                 = VphReadBits (R, 1);
  Pps->BottomFieldPicOrderInFramePresentFlag = VphReadBits (R, 1);
  Pps->NumSliceGroupsMinus1                  = VphReadUe (R);
  if (R->Err != VPH_OK) {
    return R->Err;
  }
  if ((Pps->PpsId > 255u) || (Pps->SpsId > 31u)) {
    R->Err = VPH_ERR_SYNTAX;
    return R->Err;
  }
  if (Pps->NumSliceGroupsMinus1 > 0u) {
    uint32_t MapType = VphReadUe (R);
    if (R->Err != VPH_OK) {
      return R->Err;
    }
    if (MapType == 1u) {
      /* 分散式（dispersed）：宏块按分散图案分给各切片组，分组由本层的宏块地址与组数推出，
         PPS 里没有额外的语法元素。本解析只跳读切片组的语法，不建组表。 */
    } else if (MapType == 0u) {
      for (I = 0; (I <= Pps->NumSliceGroupsMinus1) && (R->Err == VPH_OK); I++) {
        (void)VphReadUe (R); /* run_length_minus1 */
      }
    } else if (MapType == 2u) {
      for (I = 0; (I < Pps->NumSliceGroupsMinus1) && (R->Err == VPH_OK); I++) {
        (void)VphReadUe (R); /* top_left */
        (void)VphReadUe (R); /* bottom_right */
      }
    } else if ((MapType == 3u) || (MapType == 4u) || (MapType == 5u)) {
      (void)VphReadBits (R, 1); /* slice_group_change_direction_flag */
      (void)VphReadUe (R);      /* slice_group_change_rate_minus1 */
    } else if (MapType == 6u) {
      uint32_t IdBits = 0;
      uint32_t Size;
      uint32_t Value = Pps->NumSliceGroupsMinus1;
      while (Value != 0u) {
        IdBits++;
        Value >>= 1;
      }
      Size = VphReadUe (R); /* pic_size_in_map_units_minus1 */
      if (R->Err != VPH_OK) {
        return R->Err;
      }
      for (I = 0; (I <= Size) && (R->Err == VPH_OK); I++) {
        (void)VphReadBits (R, IdBits); /* slice_group_id */
      }
    } else {
      R->Err = VPH_ERR_SYNTAX;
      return R->Err;
    }
    if (R->Err != VPH_OK) {
      return R->Err;
    }
  }

  Pps->NumRefIdxL0DefaultActiveMinus1 = VphReadUe (R);
  Pps->NumRefIdxL1DefaultActiveMinus1 = VphReadUe (R);
  Pps->WeightedPredFlag               = VphReadBits (R, 1);
  Pps->WeightedBipredIdc              = VphReadBits (R, 2);
  Pps->PicInitQpMinus26               = VphReadSe (R);
  Pps->PicInitQsMinus26               = VphReadSe (R);
  Pps->ChromaQpIndexOffset            = VphReadSe (R);
  Pps->DeblockingFilterControlPresentFlag = VphReadBits (R, 1);
  Pps->ConstrainedIntraPredFlag            = VphReadBits (R, 1);
  Pps->RedundantPicCntPresentFlag          = VphReadBits (R, 1);
  if (R->Err != VPH_OK) {
    return R->Err;
  }
  if ((Pps->NumRefIdxL0DefaultActiveMinus1 > 31u) ||
      (Pps->NumRefIdxL1DefaultActiveMinus1 > 31u) ||
      (Pps->WeightedBipredIdc > 2u)) {
    R->Err = VPH_ERR_SYNTAX;
    return R->Err;
  }

  FullCount = (Sps->ChromaFormatIdc == 3u) ? 12u : 8u;
  if (VphMoreRbspData (R) != 0) {
    Pps->Transform8x8ModeFlag       = VphReadBits (R, 1);
    Pps->PicScalingMatrixPresentFlag = VphReadBits (R, 1);
    Count = 6u + ((Sps->ChromaFormatIdc == 3u) ? 6u : 2u) * Pps->Transform8x8ModeFlag;
    if (Pps->PicScalingMatrixPresentFlag != 0u) {
      for (I = 0; I < Count; I++) {
        uint32_t Present = VphReadBits (R, 1);
        if (R->Err != VPH_OK) {
          return R->Err;
        }
        if (Present != 0u) {
          uint8_t *List = (I < 6u) ? Pps->ScalingList4x4[I] : Pps->ScalingList8x8[I - 6u];
          int Rc = VphReadScalingList (R, (I < 6u) ? 16u : 64u,
                                       VphDefaultScalingList (I), List);
          if (Rc != VPH_OK) {
            return Rc;
          }
        } else {
          VphPpsScalingFallback (Sps, Pps, I);
        }
      }
    }
    Pps->SecondChromaQpIndexOffset = VphReadSe (R);
    if (R->Err != VPH_OK) {
      return R->Err;
    }
  } else {
    Pps->SecondChromaQpIndexOffset = Pps->ChromaQpIndexOffset;
  }

  /* 缩放表没写出的项按回退规则填满；pic_scaling_matrix_present_flag 为 0 时逐项等于 SPS 表。 */
  if (Pps->PicScalingMatrixPresentFlag != 0u) {
    for (I = Count; I < FullCount; I++) {
      VphPpsScalingFallback (Sps, Pps, I);
    }
  } else {
    for (I = 0; I < FullCount; I++) {
      if (I < 6u) {
        memcpy (Pps->ScalingList4x4[I], Sps->ScalingList4x4[I], 16u);
      } else {
        memcpy (Pps->ScalingList8x8[I - 6u], Sps->ScalingList8x8[I - 6u], 64u);
      }
    }
  }

  return VphCheckTrailingBits (R);
}

/* ---- 片头 -------------------------------------------------------------------------------------------------------- */

/*
 * 一片的片头。FrameNum、PicOrderCntLsb 与 NalOffset 等按码流原样保存；SliceType 保留 0～9 的原始值，
 * 判断种类时用 VphSliceTypeKind。参考表修改与加权预测表只读掉，不保存、不应用。
 */
typedef struct {
  uint32_t FirstMbInSlice;
  uint32_t SliceType;
  uint32_t PpsId;
  uint32_t FrameNum;
  uint32_t FieldPicFlag;
  uint32_t BottomFieldFlag;
  uint32_t IdrPicFlag;      /* 由 NAL 头类型 5 判定，DXVA 结构里没有这个位 */
  uint32_t IdrPicId;
  uint32_t RefPicFlag;      /* nal_ref_idc 不为 0 */
  uint32_t ColourPlaneId;
  uint32_t NumRefIdxL0ActiveMinus1;
  uint32_t NumRefIdxL1ActiveMinus1;
  uint32_t DirectSpatialMvPredFlag;
  uint32_t SpForSwitchFlag;
  uint32_t CabacInitIdc;
  uint32_t RedundantPicCnt;
  uint32_t RefPicListModificationL0;
  uint32_t RefPicListModificationL1;
  uint32_t AdaptiveRefPicMarkingModeFlag;
  uint32_t NoOutputOfPriorPicsFlag;
  uint32_t LongTermReferenceFlag;
  uint32_t Mmco;            /* 第一个 MMCO 命令；非 0 时解析停在该处 */
  int32_t  SliceQpDelta;
  int32_t  SliceQsDelta;
  uint32_t DisableDeblockingFilterIdc;
  int32_t  SliceAlphaC0OffsetDiv2;
  int32_t  SliceBetaOffsetDiv2;
  uint32_t PicOrderCntLsb;
  int32_t  DeltaPicOrderCnt[2]; /* 类型 0 只用 [1]（delta_pic_order_cnt_bottom），类型 1 用两个 */
  uint32_t NalOffset;       /* 片 NAL 的起始码在码流缓冲里的偏移 */
  uint32_t NalBytes;        /* 从起始码到下一个起始码的长度 */
} VPH_SLICE;

/*
 * dec_ref_pic_marking() 的一条参考标记命令（第 7.3.3.3、7.4.3.3 节）。First、Second 按命令号取：
 * 命令 1 的 First 是 difference_of_pic_nums_minus1；命令 2 的 First 是 long_term_pic_num；
 * 命令 3 的 First 是 difference_of_pic_nums_minus1、Second 是 long_term_frame_idx；
 * 命令 4 的 First 是 max_long_term_frame_idx_plus1；命令 6 的 Second 是 long_term_frame_idx；
 * 命令 5 没有操作数。没有的操作数记 0。
 */
typedef struct {
  uint32_t Op;
  uint32_t First;
  uint32_t Second;
} VPH_MARKING_CMD;

/* 一张图像的参考标记命令，最多与旧入口读命令时的循环上限相同。 */
#define VPH_MAX_MARKING 66u

/*
 * 一张图像的参考标记（第 7.3.3.3 节）。AdaptiveFlag 是 adaptive_ref_pic_marking_mode_flag；IDR 与
 * 非参考图像没有这个标志，记 0。命令按码流次序存放，不含结束用的命令 0，Count 是条数。
 * 同一图像各片的标记相同，调用方只取每张图像第一片的这一份。
 */
typedef struct {
  uint32_t        AdaptiveFlag;
  uint32_t        Count;
  VPH_MARKING_CMD Cmd[VPH_MAX_MARKING];
} VPH_MARKING;

/* slice_type 去掉"所有片同类型"的 +5 之后的值：0 P、1 B、2 I、3 SP、4 SI。 */
static inline uint32_t
VphSliceTypeKind (uint32_t SliceType)
{
  return SliceType % 5u;
}

/* 读掉 ref_pic_list_modification()。只用它检查语法，命令不保存。 */
static inline int
VphSkipRefPicListModification (VPH_BITS *R, uint32_t *Seen)
{
  uint32_t Idc;

  *Seen = VphReadBits (R, 1);
  if (*Seen == 0u) {
    return R->Err;
  }
  do {
    Idc = VphReadUe (R);
    if (R->Err != VPH_OK) {
      return R->Err;
    }
    if (Idc == 3u) {
      break;
    }
    if ((Idc == 0u) || (Idc == 1u)) {
      (void)VphReadUe (R); /* abs_diff_pic_num_minus1 */
    } else if (Idc == 2u) {
      (void)VphReadUe (R); /* long_term_pic_num */
    } else {
      R->Err = VPH_ERR_SYNTAX;
      return R->Err;
    }
  } while (R->Err == VPH_OK);
  return R->Err;
}

/* 读掉 pred_weight_table()。Denom 与各标志都不参与 DXVA 结构的填写。 */
static inline int
VphSkipPredWeightTable (VPH_BITS *R, const VPH_SPS *Sps, uint32_t NumRefIdxL0,
                        uint32_t NumRefIdxL1, uint32_t IsB)
{
  uint32_t I;
  uint32_t J;
  uint32_t Flag;

  (void)VphReadUe (R); /* luma_log2_weight_denom */
  if (Sps->ChromaFormatIdc != 0u) {
    (void)VphReadUe (R); /* chroma_log2_weight_denom */
  }
  if (R->Err != VPH_OK) {
    return R->Err;
  }
  for (I = 0; I <= NumRefIdxL0; I++) {
    Flag = VphReadBits (R, 1);
    if (Flag != 0u) {
      (void)VphReadSe (R); /* luma_weight_l0 */
      (void)VphReadSe (R); /* luma_offset_l0 */
    }
    if (Sps->ChromaFormatIdc != 0u) {
      Flag = VphReadBits (R, 1);
      if (Flag != 0u) {
        for (J = 0; J < 2u; J++) {
          (void)VphReadSe (R); /* chroma_weight_l0 */
          (void)VphReadSe (R); /* chroma_offset_l0 */
        }
      }
    }
    if (R->Err != VPH_OK) {
      return R->Err;
    }
  }
  if (IsB == 0u) {
    return R->Err;
  }
  for (I = 0; I <= NumRefIdxL1; I++) {
    Flag = VphReadBits (R, 1);
    if (Flag != 0u) {
      (void)VphReadSe (R); /* luma_weight_l1 */
      (void)VphReadSe (R); /* luma_offset_l1 */
    }
    if (Sps->ChromaFormatIdc != 0u) {
      Flag = VphReadBits (R, 1);
      if (Flag != 0u) {
        for (J = 0; J < 2u; J++) {
          (void)VphReadSe (R); /* chroma_weight_l1 */
          (void)VphReadSe (R); /* chroma_offset_l1 */
        }
      }
    }
    if (R->Err != VPH_OK) {
      return R->Err;
    }
  }
  return R->Err;
}

/*
 * 读 dec_ref_pic_marking() 的命令表（第 7.3.3.3 节的语法、第 7.4.3.3 节的语义）。读到命令 0 为止；
 * 命令号不在 0～6、条数超过 VPH_MAX_MARKING，或违反下面三条约束时返回 VPH_ERR_SYNTAX：
 *   - 命令 4、5、6 各至多一条（7.3.3.3 与 7.4.3.3 的约束）；
 *   - 有命令 5 时，同一份标记里不得有命令 1～3（同上的约束）；
 *   - 命令 5 不得跟在命令 6 之后。
 * 这里只做带语法元素就能判的检查。命令 5 排在命令 6 之前的写法不违反上面三条，但第 7.4.3.3 节另有
 * 一条：MaxLongTermFrameIdx 为"没有长期下标"时不得有命令 3 或 6；命令 5 把这个变量置成"没有长期
 * 下标"，所以 5 之后再有 6 的标记不合法。这一条要看 DPB 状态，与"所指的图像在不在 DPB 里""长期
 * 下标是否超过 MaxLongTermFrameIdx"一起留给解码那一步检查，见 VphMarkCurrentPicture。
 */
static inline int
VphReadMarking (VPH_BITS *R, VPH_MARKING *Marking)
{
  uint32_t I;
  uint32_t Seen123 = 0;
  uint32_t Seen4 = 0;
  uint32_t Seen5 = 0;
  uint32_t Seen6 = 0;

  memset (Marking, 0, sizeof (*Marking));
  Marking->AdaptiveFlag = 1u;
  for (I = 0; I < VPH_MAX_MARKING; I++) {
    VPH_MARKING_CMD *Cmd = &Marking->Cmd[Marking->Count];
    uint32_t Op = VphReadUe (R);

    if (R->Err != VPH_OK) {
      return R->Err;
    }
    if (Op == 0u) {
      if ((Seen5 != 0u) && (Seen123 != 0u)) {
        R->Err = VPH_ERR_SYNTAX;
        return R->Err;
      }
      return VPH_OK;
    }
    if (Op > 6u) {
      R->Err = VPH_ERR_SYNTAX;
      return R->Err;
    }
    if (((Op == 4u) && (Seen4 != 0u)) || ((Op == 5u) && ((Seen5 != 0u) || (Seen6 != 0u))) ||
        ((Op == 6u) && (Seen6 != 0u))) {
      R->Err = VPH_ERR_SYNTAX;
      return R->Err;
    }
    Cmd->Op = Op;
    if ((Op == 1u) || (Op == 3u)) {
      Cmd->First = VphReadUe (R); /* difference_of_pic_nums_minus1 */
    } else if (Op == 2u) {
      Cmd->First = VphReadUe (R); /* long_term_pic_num */
    } else if (Op == 4u) {
      Cmd->First = VphReadUe (R); /* max_long_term_frame_idx_plus1 */
    }
    if ((Op == 3u) || (Op == 6u)) {
      Cmd->Second = VphReadUe (R); /* long_term_frame_idx */
    }
    if (R->Err != VPH_OK) {
      return R->Err;
    }
    if (Op <= 3u) {
      Seen123 = 1;
    } else if (Op == 4u) {
      Seen4 = 1;
    } else if (Op == 5u) {
      Seen5 = 1;
    } else {
      Seen6 = 1;
    }
    Marking->Count++;
  }
  R->Err = VPH_ERR_SYNTAX; /* 命令表没有以命令 0 结束 */
  return R->Err;
}

/*
 * slice_header()。R 定位在片头第一个位；NalHeader 是 NAL 头字节（IDR 只由类型 5 判定，
 * 与文件头的说明一致）。NalOffset、NalBytes 是片 NAL 在码流缓冲里的位置与长度。
 *
 * 参考表修改与加权表只读掉。dec_ref_pic_marking() 有两种读法：Marking 为 NULL 时（旧入口）除 IDR 的
 * 两个标志外只认滑动窗口，出现 adaptive_ref_pic_marking_mode_flag 与任一非 0 的 MMCO 命令时把命令写进
 * Mmco 并返回 VPH_ERR_MMCO，调用方据此写出原因并停止这一帧；Marking 不为 NULL 时（新入口）把整份命令表
 * 读进 Marking，片头其余部分照读。两种读法只有这一处不同。
 */
static inline int
VphParseSliceHeaderCore (VPH_BITS *R, const VPH_SPS *Sps, const VPH_PPS *Pps, uint8_t NalHeader,
                         uint32_t NalOffset, uint32_t NalBytes, VPH_SLICE *Slice,
                         VPH_MARKING *Marking)
{
  uint32_t NalType = (uint32_t)(NalHeader & 0x1Fu);
  uint32_t NalRefIdc = (uint32_t)((NalHeader >> 5) & 3u);
  uint32_t Kind;
  uint32_t Count;
  uint32_t Flag;
  uint32_t I;

  memset (Slice, 0, sizeof (*Slice));
  if (Marking != NULL) {
    memset (Marking, 0, sizeof (*Marking));
  }
  Slice->NalOffset = NalOffset;
  Slice->NalBytes  = NalBytes;
  Slice->RefPicFlag = (NalRefIdc != 0u) ? 1u : 0u;
  Slice->IdrPicFlag = (NalType == 5u) ? 1u : 0u;

  Slice->FirstMbInSlice = VphReadUe (R);
  Slice->SliceType      = VphReadUe (R);
  Slice->PpsId          = VphReadUe (R);
  if (R->Err != VPH_OK) {
    return R->Err;
  }
  if ((Slice->SliceType > 9u) || (Slice->PpsId > 255u)) {
    R->Err = VPH_ERR_SYNTAX;
    return R->Err;
  }
  if (Pps->NumSliceGroupsMinus1 != 0u) {
    R->Err = VPH_ERR_UNSUPPORTED; /* FMO 不在本工作流的范围 */
    return R->Err;
  }
  Kind = VphSliceTypeKind (Slice->SliceType);

  if (Sps->SeparateColourPlaneFlag != 0u) {
    Slice->ColourPlaneId = VphReadBits (R, 2);
  }
  Slice->FrameNum = VphReadBits (R, Sps->Log2MaxFrameNumMinus4 + 4u);
  if (Sps->FrameMbsOnlyFlag == 0u) {
    Slice->FieldPicFlag = VphReadBits (R, 1);
    if (Slice->FieldPicFlag != 0u) {
      Slice->BottomFieldFlag = VphReadBits (R, 1);
    }
  }
  if (Slice->IdrPicFlag != 0u) {
    Slice->IdrPicId = VphReadUe (R);
  }
  if (R->Err != VPH_OK) {
    return R->Err;
  }

  if (Sps->PicOrderCntType == 0u) {
    Slice->PicOrderCntLsb = VphReadBits (R, Sps->Log2MaxPicOrderCntLsbMinus4 + 4u);
    if ((Pps->BottomFieldPicOrderInFramePresentFlag != 0u) && (Slice->FieldPicFlag == 0u)) {
      Slice->DeltaPicOrderCnt[1] = VphReadSe (R);
    }
  } else if (Sps->PicOrderCntType == 1u) {
    if (Sps->DeltaPicOrderAlwaysZeroFlag == 0u) {
      Slice->DeltaPicOrderCnt[0] = VphReadSe (R);
      if ((Pps->BottomFieldPicOrderInFramePresentFlag != 0u) && (Slice->FieldPicFlag == 0u)) {
        Slice->DeltaPicOrderCnt[1] = VphReadSe (R);
      }
    }
  }
  if (R->Err != VPH_OK) {
    return R->Err;
  }

  if (Pps->RedundantPicCntPresentFlag != 0u) {
    Slice->RedundantPicCnt = VphReadUe (R);
  }
  if (Kind == 1u) {
    Slice->DirectSpatialMvPredFlag = VphReadBits (R, 1);
  }

  Slice->NumRefIdxL0ActiveMinus1 = Pps->NumRefIdxL0DefaultActiveMinus1;
  Slice->NumRefIdxL1ActiveMinus1 = Pps->NumRefIdxL1DefaultActiveMinus1;
  if ((Kind == 0u) || (Kind == 1u) || (Kind == 3u)) {
    Flag = VphReadBits (R, 1); /* num_ref_idx_active_override_flag */
    if (Flag != 0u) {
      Slice->NumRefIdxL0ActiveMinus1 = VphReadUe (R);
      if (Kind == 1u) {
        Slice->NumRefIdxL1ActiveMinus1 = VphReadUe (R);
      }
      if ((Slice->NumRefIdxL0ActiveMinus1 > 31u) || (Slice->NumRefIdxL1ActiveMinus1 > 31u)) {
        R->Err = VPH_ERR_SYNTAX;
        return R->Err;
      }
    }
  }
  if ((Kind == 0u) || (Kind == 1u) || (Kind == 3u)) {
    int Rc = VphSkipRefPicListModification (R, &Slice->RefPicListModificationL0);
    if (Rc != VPH_OK) {
      return Rc;
    }
  }
  if (Kind == 1u) {
    int Rc = VphSkipRefPicListModification (R, &Slice->RefPicListModificationL1);
    if (Rc != VPH_OK) {
      return Rc;
    }
  }
  if (((Pps->WeightedPredFlag != 0u) && ((Kind == 0u) || (Kind == 3u))) ||
      ((Pps->WeightedBipredIdc == 1u) && (Kind == 1u))) {
    int Rc = VphSkipPredWeightTable (R, Sps, Slice->NumRefIdxL0ActiveMinus1,
                                     Slice->NumRefIdxL1ActiveMinus1, (Kind == 1u) ? 1u : 0u);
    if (Rc != VPH_OK) {
      return Rc;
    }
  }

  if (Slice->RefPicFlag != 0u) {
    if (Slice->IdrPicFlag != 0u) {
      Slice->NoOutputOfPriorPicsFlag = VphReadBits (R, 1);
      Slice->LongTermReferenceFlag   = VphReadBits (R, 1);
    } else {
      Slice->AdaptiveRefPicMarkingModeFlag = VphReadBits (R, 1);
      if (Slice->AdaptiveRefPicMarkingModeFlag != 0u) {
        if (Marking == NULL) {
          for (I = 0; I < VPH_MAX_MARKING; I++) {
            uint32_t Mmco = VphReadUe (R);
            if (R->Err != VPH_OK) {
              return R->Err;
            }
            Slice->Mmco = Mmco;
            if (Mmco == 0u) {
              break;
            }
            R->Err = VPH_ERR_MMCO;
            return R->Err;
          }
          if (I == VPH_MAX_MARKING) {
            R->Err = VPH_ERR_SYNTAX;
            return R->Err;
          }
        } else {
          int Rc = VphReadMarking (R, Marking);
          if (Rc != VPH_OK) {
            return Rc;
          }
        }
      }
    }
  }
  if (R->Err != VPH_OK) {
    return R->Err;
  }

  if ((Pps->EntropyCodingModeFlag != 0u) && (Kind != 2u) && (Kind != 4u)) {
    Slice->CabacInitIdc = VphReadUe (R);
    if (Slice->CabacInitIdc > 2u) {
      R->Err = VPH_ERR_SYNTAX;
      return R->Err;
    }
  }
  Slice->SliceQpDelta = VphReadSe (R);
  if (Kind == 3u) {
    Slice->SpForSwitchFlag = VphReadBits (R, 1);
    Slice->SliceQsDelta    = VphReadSe (R);
  } else if (Kind == 4u) {
    Slice->SliceQsDelta = VphReadSe (R);
  }
  if (Pps->DeblockingFilterControlPresentFlag != 0u) {
    Slice->DisableDeblockingFilterIdc = VphReadUe (R);
    if (Slice->DisableDeblockingFilterIdc > 2u) {
      R->Err = VPH_ERR_SYNTAX;
      return R->Err;
    }
    if (Slice->DisableDeblockingFilterIdc != 1u) {
      Slice->SliceAlphaC0OffsetDiv2 = VphReadSe (R);
      Slice->SliceBetaOffsetDiv2    = VphReadSe (R);
    }
  }
  if (R->Err != VPH_OK) {
    return R->Err;
  }

  Count = Sps->PicWidthInMbs * Sps->FrameHeightInMbs;
  if (Slice->FirstMbInSlice >= Count) {
    R->Err = VPH_ERR_RANGE;
    return R->Err;
  }
  return VPH_OK;
}

/* 旧入口：遇到 MMCO 时停在该处，返回 VPH_ERR_MMCO，命令号写在 Slice->Mmco。 */
static inline int
VphParseSliceHeader (VPH_BITS *R, const VPH_SPS *Sps, const VPH_PPS *Pps, uint8_t NalHeader,
                     uint32_t NalOffset, uint32_t NalBytes, VPH_SLICE *Slice)
{
  return VphParseSliceHeaderCore (R, Sps, Pps, NalHeader, NalOffset, NalBytes, Slice, NULL);
}

/*
 * 新入口：把 dec_ref_pic_marking() 的整份命令表读进 Marking，片头照读到底，返回 VPH_OK。
 * VPH_SLICE 的每个字段与旧入口对同一片头得到的相同；命令表另存，见 VPH_MARKING。
 */
static inline int
VphParseSliceHeaderEx (VPH_BITS *R, const VPH_SPS *Sps, const VPH_PPS *Pps, uint8_t NalHeader,
                       uint32_t NalOffset, uint32_t NalBytes, VPH_SLICE *Slice,
                       VPH_MARKING *Marking)
{
  return VphParseSliceHeaderCore (R, Sps, Pps, NalHeader, NalOffset, NalBytes, Slice, Marking);
}

/* ---- 解码图像缓冲（DPB） --------------------------------------------------------------------------------------------- */

#define VPH_MAX_DPB   16u
#define VPH_MAX_SLICES 64u

/*
 * DPB 里的一帧。只保存参考图像；非参考图像不进入这里。一帧的两个场共用一项；场编码时可以只有一场
 * 被参考、只有一场是长期参考（8.2.5.4 的命令作用于单独一场），TopLongTerm、BottomLongTerm 记两场
 * 各自的长期位，IsLongTerm 是两场的并，给 DXVA 每帧只有一个长期位用（填法见 VphFillReferences）。
 * NonExisting 是 8.2.5.2 为 frame_num 跳号生成的不存在帧：短期参考、不解码、不输出。
 */
typedef struct {
  uint32_t SurfaceIndex;       /* 表面的 Index7Bits 值 */
  uint32_t FrameNum;
  uint32_t LongTermFrameIdx;   /* 只有一场是长期参考时也是这一项的下标：两场的下标须相同 */
  int32_t  TopFieldOrderCnt;
  int32_t  BottomFieldOrderCnt;
  unsigned IsLongTerm : 1;
  unsigned TopLongTerm : 1;
  unsigned BottomLongTerm : 1;
  unsigned NonExisting : 1;
  unsigned HasTop : 1;
  unsigned HasBottom : 1;
  unsigned TopUsed : 1;
  unsigned BottomUsed : 1;
} VPH_DPB_ENTRY;

/*
 * DPB 与 POC 推导需要的上一条图像。PrevPicOrderCntMsb/Lsb 只为 POC 类型 0 保存，且只取上一条
 * 参考图像的值；PrevFrameNumOffset 与 PrevFrameNum 取上一条图像（含非参考图像）的值。
 * 含 MMCO5 的图像处理完之后四个值都按第 8.2.1.1～8.2.1.3 节改写：PrevFrameNum 与
 * PrevFrameNumOffset 取 0、PrevPicOrderCntMsb 取 0、PrevPicOrderCntLsb 取归零之后的
 * TopFieldOrderCnt（那一张是底场时取 0）。下一张图像因此不需另存"上一张含 MMCO5"的标志。
 */
typedef struct {
  VPH_DPB_ENTRY Entry[VPH_MAX_DPB];
  uint32_t Count;
  int32_t  PrevPicOrderCntMsb;
  int32_t  PrevPicOrderCntLsb;
  uint32_t PrevFrameNum;
  uint32_t PrevFrameNumOffset;
  uint32_t FeedbackNumber;     /* DXVA 的 StatusReportFeedbackNumber，从 1 起 */
  /* 8.2.5.4 的 MaxLongTermFrameIdx：HasMaxLongTermFrameIdx 为 0 即"没有长期下标" */
  uint32_t MaxLongTermFrameIdx;
  /* 第 7.4.3 节的 PrevRefFrameNum：上一个参考图像的 frame_num（含 MMCO5 之后取 0） */
  uint32_t PrevRefFrameNum;
  unsigned HasMaxLongTermFrameIdx : 1;
  unsigned HasPrevPicture : 1;
  unsigned HasPrevRef : 1;
  /*
   * 上一图的末尾一场是否已经作为参考场进入 DPB：LastWasRefField；该场是底场：LastBottomField；
   * 上一图是否 IDR 与它的 idr_pic_id：LastWasIdr、LastIdrPicId。这些字段用于判断当前场是不是
   * 上一图的第二场：同一图的两场 frame_num 相同、场标志相反，IDR 还要 idr_pic_id 相同。
   */
  unsigned LastWasRefField : 1;
  unsigned LastWasIdr : 1;
  unsigned LastBottomField : 1;
  uint32_t LastFrameNum;
  uint32_t LastIdrPicId;
  uint32_t LastEntry;
} VPH_DPB;

static inline void
VphDpbInit (VPH_DPB *Dpb)
{
  memset (Dpb, 0, sizeof (*Dpb));
  Dpb->FeedbackNumber = 1u;
}

static inline uint32_t
VphMaxFrameNum (const VPH_SPS *Sps)
{
  return (uint32_t)1u << (Sps->Log2MaxFrameNumMinus4 + 4u);
}

/* 一项还有没有场被参考：两场都不被参考即整帧不再被参考（第 8.2.5 节的 NOTE 2）。 */
static inline int
VphEntryIsUsed (const VPH_DPB_ENTRY *Entry)
{
  return ((Entry->TopUsed != 0u) || (Entry->BottomUsed != 0u)) ? 1 : 0;
}

/* 一项有没有场是短期参考（第 8.2.5.3 节的 numShortTerm 按帧计，只看被参考的那几场）。 */
static inline int
VphEntryIsShortTerm (const VPH_DPB_ENTRY *Entry)
{
  if ((Entry->TopUsed != 0u) && (Entry->TopLongTerm == 0u)) {
    return 1;
  }
  if ((Entry->BottomUsed != 0u) && (Entry->BottomLongTerm == 0u)) {
    return 1;
  }
  return 0;
}

/*
 * 滑动窗口：参考图像已满时移走一帧。优先移走 FrameNumWrap 最小的短期参考，没有短期参考时
 * 移走 LongTermFrameIdx 最小的长期参考（8.2.2.3）。FrameNumWrap 大于当前 frame_num 时减
 * MaxFrameNum。
 * 一项的两场可以一场短期、一场长期（MMCO 作用于单独一场的中间态）：有一场是短期参考就按短期
 * 参加比较，选中的整项移走（两场一起不再被参考）。
 */
static inline int
VphDpbSlidingWindow (VPH_DPB *Dpb, uint32_t MaxFrameNum, uint32_t CurrentFrameNum)
{
  int32_t  BestWrap = 0;
  int32_t  BestLong = 0;
  uint32_t Best = VPH_MAX_DPB;
  uint32_t I;

  for (I = 0; I < Dpb->Count; I++) {
    int32_t Wrap;
    if (VphEntryIsShortTerm (&Dpb->Entry[I]) == 0) {
      continue;
    }
    Wrap = (int32_t)Dpb->Entry[I].FrameNum;
    if (Dpb->Entry[I].FrameNum > CurrentFrameNum) {
      Wrap -= (int32_t)MaxFrameNum;
    }
    if ((Best == VPH_MAX_DPB) || (Wrap < BestWrap)) {
      Best     = I;
      BestWrap = Wrap;
    }
  }
  if (Best == VPH_MAX_DPB) {
    for (I = 0; I < Dpb->Count; I++) {
      if (Dpb->Entry[I].IsLongTerm == 0u) {
        continue;
      }
      if ((Best == VPH_MAX_DPB) || ((int32_t)Dpb->Entry[I].LongTermFrameIdx < BestLong)) {
        Best     = I;
        BestLong = (int32_t)Dpb->Entry[I].LongTermFrameIdx;
      }
    }
  }
  if (Best == VPH_MAX_DPB) {
    return VPH_ERR_STATE;
  }
  if ((Best + 1u) < Dpb->Count) {
    memmove (&Dpb->Entry[Best], &Dpb->Entry[Best + 1u],
             (Dpb->Count - Best - 1u) * sizeof (Dpb->Entry[0]));
  }
  Dpb->Count--;
  return VPH_OK;
}

/*
 * 当前场是不是上一图的第二场：上一场已作为参考场进入 DPB，frame_num 相同、场标志相反；
 * 两张图像的 IDR 标志必须相同，IDR 图像还要 idr_pic_id 相同。连续两个 IDR 图像的首场
 * 因此不能并成一场，第二个 IDR 仍会清空 DPB。
 */
static inline int
VphIsSecondField (const VPH_DPB *Dpb, const VPH_SLICE *Slice)
{
  if ((Slice->FieldPicFlag == 0u) || (Slice->RefPicFlag == 0u) ||
      (Dpb->LastWasRefField == 0u) || (Dpb->LastFrameNum != Slice->FrameNum) ||
      (Dpb->LastBottomField == Slice->BottomFieldFlag) || (Dpb->LastEntry >= Dpb->Count)) {
    return 0;
  }
  if ((Slice->IdrPicFlag != 0u) != (Dpb->LastWasIdr != 0u)) {
    return 0;
  }
  if ((Slice->IdrPicFlag != 0u) && (Dpb->LastIdrPicId != Slice->IdrPicId)) {
    return 0;
  }
  return 1;
}

/*
 * 把当前图像加进 DPB，并按 IDR 或滑动窗口标记参考。第二场与第一场的 frame_num 相同、
 * 底场标志相反时并入同一帧，IDR 还要求 idr_pic_id 相同。非参考图像不进 DPB。
 * Top、Bottom 是已经推好的两场 POC。
 */
static inline int
VphDpbAdd (VPH_DPB *Dpb, const VPH_SPS *Sps, const VPH_SLICE *Slice, int32_t Top, int32_t Bottom,
           uint32_t SurfaceIndex)
{
  uint32_t Idx;
  uint32_t MaxRef = Sps->MaxNumRefFrames;
  uint32_t MaxFrameNum = VphMaxFrameNum (Sps);
  int      Pair = 0;

  if (MaxRef > VPH_MAX_DPB) {
    return VPH_ERR_RANGE;
  }
  if (VphIsSecondField (Dpb, Slice) != 0) {
    Idx  = Dpb->LastEntry;
    Pair = 1;
  } else if (Slice->RefPicFlag != 0u) {
    int Rc;
    if (MaxRef == 0u) {
      return VPH_ERR_RANGE;
    }
    if (Dpb->Count >= MaxRef) {
      Rc = VphDpbSlidingWindow (Dpb, MaxFrameNum, Slice->FrameNum);
      if (Rc != VPH_OK) {
        return Rc;
      }
    }
    if (Dpb->Count >= VPH_MAX_DPB) {
      return VPH_ERR_RANGE;
    }
    Idx = Dpb->Count;
    memset (&Dpb->Entry[Idx], 0, sizeof (Dpb->Entry[Idx]));
    Dpb->Entry[Idx].SurfaceIndex = SurfaceIndex;
    Dpb->Entry[Idx].FrameNum     = Slice->FrameNum;
    Dpb->Count++;
  } else {
    Dpb->LastWasRefField = 0;
    Dpb->LastWasIdr      = (Slice->IdrPicFlag != 0u) ? 1u : 0u;
    Dpb->LastFrameNum    = Slice->FrameNum;
    Dpb->LastIdrPicId    = Slice->IdrPicId;
    Dpb->LastBottomField = Slice->BottomFieldFlag;
    return VPH_OK;
  }

  if (Pair == 0) {
    Dpb->Entry[Idx].SurfaceIndex = SurfaceIndex;
  }
  if (Slice->FieldPicFlag != 0u) {
    if (Slice->BottomFieldFlag == 0u) {
      Dpb->Entry[Idx].HasTop           = 1;
      Dpb->Entry[Idx].TopFieldOrderCnt = Top;
      if (Slice->RefPicFlag != 0u) {
        Dpb->Entry[Idx].TopUsed = 1;
      }
    } else {
      Dpb->Entry[Idx].HasBottom           = 1;
      Dpb->Entry[Idx].BottomFieldOrderCnt = Bottom;
      if (Slice->RefPicFlag != 0u) {
        Dpb->Entry[Idx].BottomUsed = 1;
      }
    }
  } else {
    Dpb->Entry[Idx].HasTop              = 1;
    Dpb->Entry[Idx].HasBottom           = 1;
    Dpb->Entry[Idx].TopFieldOrderCnt    = Top;
    Dpb->Entry[Idx].BottomFieldOrderCnt = Bottom;
    if (Slice->RefPicFlag != 0u) {
      Dpb->Entry[Idx].TopUsed    = 1;
      Dpb->Entry[Idx].BottomUsed = 1;
    }
  }
  if ((Slice->IdrPicFlag != 0u) && (Slice->LongTermReferenceFlag != 0u)) {
    /* long_term_reference_flag 为 1 的 IDR 图像整帧记长期下标 0（第 8.2.5.1 节），两场都是长期参考 */
    Dpb->Entry[Idx].IsLongTerm       = 1;
    Dpb->Entry[Idx].TopLongTerm      = 1;
    Dpb->Entry[Idx].BottomLongTerm   = 1;
    Dpb->Entry[Idx].LongTermFrameIdx = 0;
    Dpb->Entry[Idx].TopUsed          = 1;
    Dpb->Entry[Idx].BottomUsed       = 1;
  }

  Dpb->LastWasRefField = ((Slice->FieldPicFlag != 0u) && (Slice->RefPicFlag != 0u)) ? 1u : 0u;
  Dpb->LastWasIdr      = (Slice->IdrPicFlag != 0u) ? 1u : 0u;
  Dpb->LastBottomField = Slice->BottomFieldFlag;
  Dpb->LastFrameNum    = Slice->FrameNum;
  Dpb->LastIdrPicId    = Slice->IdrPicId;
  Dpb->LastEntry       = Idx;
  return VPH_OK;
}

/*
 * POC 推导的输入：上一条图像（含非参考图像）的 frame_num 与 FrameNumOffset，以及类型 0 用的
 * 上一条参考图像的 PicOrderCntMsb 与 pic_order_cnt_lsb（第 8.2.1.1～8.2.1.3 节）。
 */
typedef struct {
  uint32_t PrevFrameNum;
  uint32_t PrevFrameNumOffset;
  int32_t  PrevPicOrderCntMsb;
  int32_t  PrevPicOrderCntLsb;
} VPH_POC_PREV;

/*
 * VphComputePocFrom 的出参：两场 POC、这一张的 FrameNumOffset，以及类型 0 的 PicOrderCntMsb
 * 与 pic_order_cnt_lsb（其余 POC 类型记 0）。
 */
typedef struct {
  int32_t  TopFieldOrderCnt;
  int32_t  BottomFieldOrderCnt;
  uint32_t FrameNumOffset;
  int32_t  PicOrderCntMsb;
  int32_t  PicLsb;
} VPH_POC_RESULT;

/*
 * 按 8.2.1 由 Prev 推出两场 POC。类型 0 用 Msb/Lsb，类型 1 用帧号偏移与循环偏置，类型 2 只按
 * 帧号。IDR 图像从 0 开始。不改 Prev，也不改 DPB：写回 DPB 的时机由调用方定，含 MMCO5 的图像
 * 要在归零之后改写 Prev* 字段。
 */
static inline int
VphComputePocFrom (const VPH_POC_PREV *Prev, const VPH_SPS *Sps, const VPH_SLICE *Slice,
                   VPH_POC_RESULT *Poc)
{
  uint32_t MaxFrameNum = VphMaxFrameNum (Sps);
  uint32_t FrameNumOffset;
  int32_t  Top = 0;
  int32_t  Bottom = 0;

  Poc->PicOrderCntMsb = 0;
  Poc->PicLsb         = 0;
  if (Slice->IdrPicFlag != 0u) {
    FrameNumOffset = 0;
  } else if (Prev->PrevFrameNum > Slice->FrameNum) {
    FrameNumOffset = Prev->PrevFrameNumOffset + MaxFrameNum;
  } else {
    FrameNumOffset = Prev->PrevFrameNumOffset;
  }

  if (Sps->PicOrderCntType == 0u) {
    int32_t  Msb;
    int32_t  Lsb = (int32_t)Slice->PicOrderCntLsb;
    uint32_t MaxLsb = (uint32_t)1u << (Sps->Log2MaxPicOrderCntLsbMinus4 + 4u);

    if (Slice->IdrPicFlag != 0u) {
      Msb = 0;
    } else {
      Msb = Prev->PrevPicOrderCntMsb;
      if ((Lsb < Prev->PrevPicOrderCntLsb) &&
          ((Prev->PrevPicOrderCntLsb - Lsb) >= (int32_t)(MaxLsb / 2u))) {
        Msb += (int32_t)MaxLsb;
      } else if ((Lsb > Prev->PrevPicOrderCntLsb) &&
                 ((Lsb - Prev->PrevPicOrderCntLsb) > (int32_t)(MaxLsb / 2u))) {
        Msb -= (int32_t)MaxLsb;
      }
    }
    if (Slice->FieldPicFlag == 0u) {
      Top    = Msb + Lsb;
      Bottom = Top + Slice->DeltaPicOrderCnt[1];
    } else if (Slice->BottomFieldFlag == 0u) {
      Top    = Msb + Lsb;
      Bottom = Top + Slice->DeltaPicOrderCnt[1];
    } else {
      Bottom = Msb + Lsb;
      Top    = Bottom - Slice->DeltaPicOrderCnt[1];
    }
    Poc->PicOrderCntMsb = Msb;
    Poc->PicLsb         = Lsb;
  } else if (Sps->PicOrderCntType == 1u) {
    uint32_t AbsFrameNum = FrameNumOffset + Slice->FrameNum;
    int32_t  Expected = 0;
    uint32_t I;

    if ((Slice->RefPicFlag == 0u) && (AbsFrameNum > 0u)) {
      AbsFrameNum--;
    }
    if ((Sps->NumRefFramesInPicOrderCntCycle != 0u) && (AbsFrameNum > 0u)) {
      uint32_t CycleCount = (AbsFrameNum - 1u) / Sps->NumRefFramesInPicOrderCntCycle;
      uint32_t InCycle    = (AbsFrameNum - 1u) % Sps->NumRefFramesInPicOrderCntCycle;
      int32_t  CycleSum   = 0;
      for (I = 0; I < Sps->NumRefFramesInPicOrderCntCycle; I++) {
        CycleSum += Sps->OffsetForRefFrame[I];
      }
      Expected = (int32_t)CycleCount * CycleSum;
      for (I = 0; I <= InCycle; I++) {
        Expected += Sps->OffsetForRefFrame[I];
      }
    }
    if (Slice->RefPicFlag == 0u) {
      Expected += Sps->OffsetForNonRefPic;
    }
    if (Slice->FieldPicFlag == 0u) {
      Top    = Expected + Slice->DeltaPicOrderCnt[0];
      Bottom = Top + Sps->OffsetForTopToBottomField + Slice->DeltaPicOrderCnt[1];
    } else if (Slice->BottomFieldFlag == 0u) {
      Top    = Expected + Slice->DeltaPicOrderCnt[0];
      Bottom = Top + Sps->OffsetForTopToBottomField;
    } else {
      /* 8.2.1.2 的底场：expectedPicOrderCnt + offset_for_top_to_bottom_field + delta_pic_order_cnt[0]。
         Top 是 DPB 用的另一场，按同一偏移推回。 */
      Bottom = Expected + Sps->OffsetForTopToBottomField + Slice->DeltaPicOrderCnt[0];
      Top    = Bottom - Sps->OffsetForTopToBottomField;
    }
  } else if (Sps->PicOrderCntType == 2u) {
    int32_t Temp = (int32_t)(2u * (FrameNumOffset + Slice->FrameNum));
    if (Slice->RefPicFlag == 0u) {
      Temp--;
    }
    Top    = Temp;
    Bottom = Temp;
  } else {
    return VPH_ERR_SYNTAX;
  }

  Poc->FrameNumOffset      = FrameNumOffset;
  Poc->TopFieldOrderCnt    = Top;
  Poc->BottomFieldOrderCnt = Bottom;
  return VPH_OK;
}

/*
 * 推出两场 POC，并按"上一条图像"改写 DPB 的 Prev* 字段。签名与返回码与改动前相同。
 */
static inline int
VphComputePoc (VPH_DPB *Dpb, const VPH_SPS *Sps, const VPH_SLICE *Slice,
               int32_t *TopFieldOrderCnt, int32_t *BottomFieldOrderCnt)
{
  VPH_POC_PREV   Prev;
  VPH_POC_RESULT Poc;
  int            Rc;

  Prev.PrevFrameNum       = Dpb->PrevFrameNum;
  Prev.PrevFrameNumOffset = Dpb->PrevFrameNumOffset;
  Prev.PrevPicOrderCntMsb = Dpb->PrevPicOrderCntMsb;
  Prev.PrevPicOrderCntLsb = Dpb->PrevPicOrderCntLsb;
  Rc = VphComputePocFrom (&Prev, Sps, Slice, &Poc);
  if (Rc != VPH_OK) {
    return Rc;
  }
  /* 类型 0 的两个值只取参考图像（第 8.2.1.1 节）；类型 1、2 的帧号取每一条图像 */
  if ((Sps->PicOrderCntType == 0u) && (Slice->RefPicFlag != 0u)) {
    Dpb->PrevPicOrderCntMsb = Poc.PicOrderCntMsb;
    Dpb->PrevPicOrderCntLsb = Poc.PicLsb;
    Dpb->HasPrevRef         = 1;
  }
  Dpb->PrevFrameNumOffset = Poc.FrameNumOffset;
  Dpb->PrevFrameNum       = Slice->FrameNum;
  Dpb->HasPrevPicture     = 1;
  *TopFieldOrderCnt       = Poc.TopFieldOrderCnt;
  *BottomFieldOrderCnt    = Poc.BottomFieldOrderCnt;
  return VPH_OK;
}

/* ---- DXVA 结构的填写 ------------------------------------------------------------------------------------------------ */

/*
 * 把当前帧的可参考图像填进 RefFrameList。语义按 DXVA 的标准 H.264 结构：AssociatedFlag 是
 * 长期参考，FrameNumList 对长期参考是 LongTermFrameIdx，UsedForReferenceFlags 两位一帧。
 * 没有用到的项写 0xFF 与 0（见文件头的说明）。
 * NonExistingFrameFlags 置位的项是 8.2.5.2 为 frame_num 跳号生成的不存在帧（库的 DXVA 结构说明：
 * 位图与 RefFrameList 逐位对应，两项 POC 填 0）。AssociatedFlag 取一项两场的并：一帧只有一个长期
 * 位，只有一场是长期参考时（MMCO 作用于单个场的中间态）这一位仍置位、FrameNumList 填
 * LongTermFrameIdx，与 FFmpeg 的 DXVA2 前端按帧取长期位、MPP 与库按帧一个长期位的约定相同
 * [参考: ext-src/ffmpeg-libavcodec/libavcodec/dxva2_h264.c:71-83]。
 */
static inline void
VphFillReferences (const VPH_DPB *Dpb, DXVA_PicParams_H264 *PicParams)
{
  uint32_t I;
  uint32_t Out = 0;

  for (I = 0; I < 16u; I++) {
    PicParams->RefFrameList[I].bPicEntry = 0xFFu;
    PicParams->FrameNumList[I]           = 0;
    PicParams->FieldOrderCntList[I][0]   = 0;
    PicParams->FieldOrderCntList[I][1]   = 0;
  }
  for (I = 0; (I < Dpb->Count) && (Out < 16u); I++) {
    const VPH_DPB_ENTRY *Entry = &Dpb->Entry[I];

    if ((Entry->TopUsed == 0u) && (Entry->BottomUsed == 0u)) {
      continue;
    }
    PicParams->RefFrameList[Out].Index7Bits     = (UCHAR)(Entry->SurfaceIndex & 0x7Fu);
    PicParams->RefFrameList[Out].AssociatedFlag = (UCHAR)(Entry->IsLongTerm != 0u);
    PicParams->FrameNumList[Out] = (USHORT)((Entry->IsLongTerm != 0u) ? Entry->LongTermFrameIdx
                                                                     : Entry->FrameNum);
    PicParams->FieldOrderCntList[Out][0] = (Entry->TopUsed != 0u) ? Entry->TopFieldOrderCnt : 0;
    PicParams->FieldOrderCntList[Out][1] = (Entry->BottomUsed != 0u) ? Entry->BottomFieldOrderCnt : 0;
    if (Entry->TopUsed != 0u) {
      PicParams->UsedForReferenceFlags |= (UINT)(1u << (2u * Out));
    }
    if (Entry->BottomUsed != 0u) {
      PicParams->UsedForReferenceFlags |= (UINT)(1u << ((2u * Out) + 1u));
    }
    if (Entry->NonExisting != 0u) {
      PicParams->NonExistingFrameFlags |= (USHORT)(1u << Out);
    }
    Out++;
  }
}

/*
 * 填 DXVA_PicParams_H264。POC 已经推到 Top、Bottom；参考表取自加入当前图像之前的 DPB。
 * parse 与 rps 的参考表修改不在标准 DXVA 结构里，本函数不生成。
 */
static inline void
VphFillPicParams (const VPH_SPS *Sps, const VPH_PPS *Pps, const VPH_SLICE *Slice,
                  const VPH_DPB *Dpb, uint32_t SurfaceIndex, int32_t Top, int32_t Bottom,
                  DXVA_PicParams_H264 *PicParams)
{
  uint32_t Kind = VphSliceTypeKind (Slice->SliceType);

  memset (PicParams, 0, sizeof (*PicParams));
  PicParams->wFrameWidthInMbsMinus1  = (USHORT)(Sps->PicWidthInMbs - 1u);
  PicParams->wFrameHeightInMbsMinus1 = (USHORT)(Sps->FrameHeightInMbs - 1u);
  PicParams->CurrPic.Index7Bits      = (UCHAR)(SurfaceIndex & 0x7Fu);
  PicParams->CurrPic.AssociatedFlag  =
      (UCHAR)(((Slice->FieldPicFlag != 0u) && (Slice->BottomFieldFlag != 0u)) ? 1u : 0u);
  PicParams->num_ref_frames = (UCHAR)((Sps->MaxNumRefFrames > 16u) ? 16u : Sps->MaxNumRefFrames);

  PicParams->field_pic_flag                 = (Slice->FieldPicFlag != 0u);
  PicParams->MbaffFrameFlag                 =
      (USHORT)((Sps->MbAdaptiveFrameFieldFlag != 0u) && (Slice->FieldPicFlag == 0u));
  PicParams->residual_colour_transform_flag = (USHORT)(Sps->SeparateColourPlaneFlag != 0u);
  PicParams->sp_for_switch_flag             = (USHORT)(Slice->SpForSwitchFlag != 0u);
  PicParams->chroma_format_idc              = (USHORT)(Sps->ChromaFormatIdc & 3u);
  PicParams->RefPicFlag                     = (USHORT)(Slice->RefPicFlag != 0u);
  PicParams->constrained_intra_pred_flag    = (USHORT)(Pps->ConstrainedIntraPredFlag != 0u);
  PicParams->weighted_pred_flag             = (USHORT)(Pps->WeightedPredFlag != 0u);
  PicParams->weighted_bipred_idc            = (USHORT)(Pps->WeightedBipredIdc & 3u);
  PicParams->MbsConsecutiveFlag             = 1;
  PicParams->frame_mbs_only_flag            = (USHORT)(Sps->FrameMbsOnlyFlag != 0u);
  PicParams->transform_8x8_mode_flag        = (USHORT)(Pps->Transform8x8ModeFlag != 0u);
  PicParams->MinLumaBipredSize8x8Flag       = (USHORT)(Sps->Direct8x8InferenceFlag != 0u);
  PicParams->IntraPicFlag                   = (USHORT)((Kind == 2u) || (Kind == 4u));
  PicParams->bit_depth_luma_minus8          = (UCHAR)Sps->BitDepthLumaMinus8;
  PicParams->bit_depth_chroma_minus8        = (UCHAR)Sps->BitDepthChromaMinus8;
  PicParams->Reserved16Bits                 = 3;
  PicParams->StatusReportFeedbackNumber     = Dpb->FeedbackNumber;

  /* 帧图两项都填；场图只填当前场那一项，另一项为 0（顶场 [0]、底场 [1]），与 FFmpeg 的 DXVA2
     前端、本项目 Vulkan 前端和 MPP 的填法相同。DPB 里与 VphDecodePicture 出参的两场 POC 不受影响。 */
  if (Slice->FieldPicFlag == 0u) {
    PicParams->CurrFieldOrderCnt[0] = Top;
    PicParams->CurrFieldOrderCnt[1] = Bottom;
  } else if (Slice->BottomFieldFlag == 0u) {
    PicParams->CurrFieldOrderCnt[0] = Top;
  } else {
    PicParams->CurrFieldOrderCnt[1] = Bottom;
  }

  VphFillReferences (Dpb, PicParams);

  PicParams->pic_init_qs_minus26              = (CHAR)Pps->PicInitQsMinus26;
  PicParams->chroma_qp_index_offset           = (CHAR)Pps->ChromaQpIndexOffset;
  PicParams->second_chroma_qp_index_offset    = (CHAR)Pps->SecondChromaQpIndexOffset;
  PicParams->ContinuationFlag                 = 1;
  PicParams->pic_init_qp_minus26              = (CHAR)Pps->PicInitQpMinus26;
  /* 两项取 PPS 的缺省值，不取片头覆盖后的值：硬件自己解片头，按片头的覆盖与场图规则从这个缺省值
     推有效个数。片头的覆盖值留在 VPH_SLICE 里，跳过权重表时用。 */
  PicParams->num_ref_idx_l0_active_minus1     = (UCHAR)Pps->NumRefIdxL0DefaultActiveMinus1;
  PicParams->num_ref_idx_l1_active_minus1     = (UCHAR)Pps->NumRefIdxL1DefaultActiveMinus1;
  PicParams->Reserved8BitsA                   = 0;
  /* NonExistingFrameFlags 由 VphFillReferences 按 DPB 里不存在帧的位置置位；进入本函数时结构已清零 */
  PicParams->frame_num                        = (USHORT)Slice->FrameNum;
  PicParams->log2_max_frame_num_minus4        = (UCHAR)Sps->Log2MaxFrameNumMinus4;
  PicParams->pic_order_cnt_type               = (UCHAR)Sps->PicOrderCntType;
  PicParams->log2_max_pic_order_cnt_lsb_minus4 = (UCHAR)Sps->Log2MaxPicOrderCntLsbMinus4;
  PicParams->delta_pic_order_always_zero_flag = (UCHAR)(Sps->DeltaPicOrderAlwaysZeroFlag != 0u);
  PicParams->direct_8x8_inference_flag        = (UCHAR)(Sps->Direct8x8InferenceFlag != 0u);
  PicParams->entropy_coding_mode_flag         = (UCHAR)(Pps->EntropyCodingModeFlag != 0u);
  PicParams->pic_order_present_flag           =
      (UCHAR)(Pps->BottomFieldPicOrderInFramePresentFlag != 0u);
  PicParams->num_slice_groups_minus1          = (UCHAR)Pps->NumSliceGroupsMinus1;
  PicParams->slice_group_map_type             = 0; /* FMO 不在本工作流的范围 */
  PicParams->deblocking_filter_control_present_flag =
      (UCHAR)(Pps->DeblockingFilterControlPresentFlag != 0u);
  PicParams->redundant_pic_cnt_present_flag   =
      (UCHAR)(Pps->RedundantPicCntPresentFlag != 0u);
  PicParams->Reserved8BitsB                   = 0;
  PicParams->slice_group_change_rate_minus1   = 0;
}

/*
 * 这一张图的 POC（排序与打印用）：帧图取顶场那一项；场图取当前场那一项（底场为 [1]），因为
 * VphFillPicParams 对场图只填当前场，另一项是 0。
 */
static inline int32_t
VphCurrPicPoc (const DXVA_PicParams_H264 *PicParams)
{
  if ((PicParams->field_pic_flag != 0u) && (PicParams->CurrPic.AssociatedFlag != 0u)) {
    return PicParams->CurrFieldOrderCnt[1];
  }
  return PicParams->CurrFieldOrderCnt[0];
}

/*
 * 填 DXVA_Qmatrix_H264。第一部分已经把缩放表按码流的之字形次序原样保存，这就是 DXVA 要的
 * 次序，直接拷贝；PPS 解析已经按缺省、Flat 或回退规则填满了各表。
 */
static inline void
VphFillQmatrix (const VPH_PPS *Pps, DXVA_Qmatrix_H264 *Qmatrix)
{
  uint32_t I;

  for (I = 0; I < 6u; I++) {
    memcpy (Qmatrix->bScalingLists4x4[I], Pps->ScalingList4x4[I], 16u);
  }
  for (I = 0; I < 2u; I++) {
    memcpy (Qmatrix->bScalingLists8x8[I], Pps->ScalingList8x8[I], 64u);
  }
}

/*
 * 解一帧：核对同一帧的各片，推出 POC，填三种 DXVA 结构，再按 IDR 或滑动窗口更新 DPB。
 * 同一个片数组必须属于同一帧：frame_num、场标志、参数集与 nal_ref_idc 相同（7.4.1.2.4 判新图像的
 * 九条）；片类型可以不同（7.4.3：同一图像的各片只有 slice_type 落在 5～9 时才要求彼此相同或相差 5），
 * 图一级的字段取第一片。返回 0 表示成功；失败时调用方按返回码写原因（VPH_ERR_MMCO 的 MMCO 命令在
 * Slices[0].Mmco）。
 */
static inline int
VphDecodePicture (VPH_DPB *Dpb, const VPH_SPS *Sps, const VPH_PPS *Pps,
                  const VPH_SLICE *Slices, uint32_t SliceCount, uint32_t SurfaceIndex,
                  DXVA_PicParams_H264 *PicParams, DXVA_Qmatrix_H264 *Qmatrix,
                  DXVA_Slice_H264_Short *SliceShort, int32_t *CurrFieldOrderCnt)
{
  uint32_t I;
  int32_t  Top;
  int32_t  Bottom;
  int      Rc;
  int      SecondField;

  if ((SliceCount == 0u) || (SliceCount > VPH_MAX_SLICES)) {
    return VPH_ERR_RANGE;
  }
  if ((SurfaceIndex > 127u) || (Pps->NumSliceGroupsMinus1 != 0u) ||
      (VphFormatSupported (Sps) == 0) || (Pps->SpsId != Sps->SpsId)) {
    return VPH_ERR_UNSUPPORTED;
  }
  if ((Sps->FrameHeightInMbs > 65536u) || (Sps->MaxNumRefFrames > VPH_MAX_DPB)) {
    return VPH_ERR_RANGE;
  }
  if (Slices[0].FirstMbInSlice != 0u) {
    return VPH_ERR_SYNTAX;
  }
  for (I = 0; I < SliceCount; I++) {
    if ((Slices[I].PpsId != Pps->PpsId) || (Slices[I].FrameNum != Slices[0].FrameNum) ||
        (Slices[I].FieldPicFlag != Slices[0].FieldPicFlag) ||
        (Slices[I].BottomFieldFlag != Slices[0].BottomFieldFlag) ||
        (Slices[I].IdrPicFlag != Slices[0].IdrPicFlag) ||
        (Slices[I].RefPicFlag != Slices[0].RefPicFlag)) {
      return VPH_ERR_SYNTAX;
    }
  }

  /* 一场的 IDR 图像的第二场与第一场属于同一图像，不清 DPB，第二场并入同一项。 */
  SecondField = VphIsSecondField (Dpb, &Slices[0]);
  if ((Slices[0].IdrPicFlag != 0u) && (SecondField == 0)) {
    Dpb->Count             = 0;
    Dpb->PrevPicOrderCntMsb = 0;
    Dpb->PrevPicOrderCntLsb = 0;
    Dpb->PrevFrameNum      = 0;
    Dpb->PrevFrameNumOffset = 0;
    Dpb->HasPrevPicture    = 0;
    Dpb->HasPrevRef        = 0;
    Dpb->LastWasRefField   = 0;
    Dpb->LastWasIdr        = 0;
    Dpb->LastIdrPicId      = 0;
  }

  Rc = VphComputePoc (Dpb, Sps, &Slices[0], &Top, &Bottom);
  if (Rc != VPH_OK) {
    return Rc;
  }
  VphFillPicParams (Sps, Pps, &Slices[0], Dpb, SurfaceIndex, Top, Bottom, PicParams);
  VphFillQmatrix (Pps, Qmatrix);
  for (I = 0; I < SliceCount; I++) {
    SliceShort[I].BSNALunitDataLocation = (UINT)Slices[I].NalOffset;
    SliceShort[I].SliceBytesInBuffer    = (UINT)Slices[I].NalBytes;
    SliceShort[I].wBadSliceChopping     = 0;
  }
  if (CurrFieldOrderCnt != NULL) {
    CurrFieldOrderCnt[0] = Top;
    CurrFieldOrderCnt[1] = Bottom;
  }

  Rc = VphDpbAdd (Dpb, Sps, &Slices[0], Top, Bottom, SurfaceIndex);
  if (Rc != VPH_OK) {
    return Rc;
  }
  Dpb->FeedbackNumber++;
  return VPH_OK;
}

/* ---- 参考标记、不存在帧与新解码入口 ---------------------------------------------------------------------------------- */

/*
 * 取表面号的回调，给 8.2.5.2 为 frame_num 跳号生成的不存在帧用：不存在帧不解码，但要占一块表面
 * 才能写进 RefFrameList。FrameNum 是那个不存在帧的 frame_num。返回 VPH_OK 时 *SurfaceIndex 是
 * 分到的号；其他返回码让 VphDecodePictureEx 返回 VPH_ERR_RANGE。
 */
typedef int (*VPH_PICK_SURFACE) (void *Ctx, uint32_t FrameNum, uint32_t *SurfaceIndex);

/*
 * 一张图像处理完之后向调用方报出的信息。两项 POC 是归零之后的值（含 MMCO5 的图像减去了
 * tempPicOrderCnt，第 8.2.1 节末段）。三个数组都不超过参考 DPB 的项数（VPH_MAX_DPB）：
 *   - NewNonExisting*：本张触发的跳号新加的不存在帧，按生成的次序；
 *   - UnusedSurface：本张标记之后不再被参考的表面号（输出 DPB 据此更新"仍被参考"）；
 *   - MixedFrameNum：参考表里两场长期位不同的帧（两场都已在 DPB 里才算；DXVA 每帧只有一个长期位，
 *     调用方据此写一行 INFO）。
 * 失败时 ErrorOp、ErrorPicNum、ErrorFrameNum 写参考标记所指的图像（ErrorOp 为 0 表示不是参考标记
 * 的问题，ErrorPicNum 是有符号的 picNumX 或 LongTermPicNum）；GapFrameNum、GapPrevRefFrameNum 写
 * frame_num 跳号被拒的两个取值。FrameNum 是本张的 frame_num，任何返回码下都有值（切片数为 0 时
 * 无从取，记 0），供调用方在取不到表面号、DPB 满一类失败里写原因。
 */
typedef struct {
  int32_t  TopFieldOrderCnt;
  int32_t  BottomFieldOrderCnt;
  uint32_t FrameNum;
  uint32_t RefPic;
  uint32_t Idr;
  uint32_t NoOutputOfPriorPics;
  uint32_t HasMmco5;
  uint32_t SecondField;
  uint32_t NewNonExistingCount;
  uint32_t NewNonExistingFrameNum[VPH_MAX_DPB];
  uint32_t NewNonExistingSurface[VPH_MAX_DPB];
  uint32_t UnusedCount;
  uint32_t UnusedSurface[VPH_MAX_DPB];
  uint32_t MixedCount;
  uint32_t MixedFrameNum[VPH_MAX_DPB];
  uint32_t ErrorOp;
  int32_t  ErrorPicNum;
  uint32_t ErrorFrameNum;
  uint32_t GapFrameNum;
  uint32_t GapPrevRefFrameNum;
} VPH_PICTURE_INFO;

/* 帧级的长期位是两场长期位的并；两场都不是长期参考时长期下标清 0（见 VphFillReferences）。 */
static inline void
VphEntrySyncLongTerm (VPH_DPB_ENTRY *Entry)
{
  Entry->IsLongTerm = ((Entry->TopLongTerm != 0u) || (Entry->BottomLongTerm != 0u)) ? 1u : 0u;
  if (Entry->IsLongTerm == 0u) {
    Entry->LongTermFrameIdx = 0u;
  }
}

/* 8.2.4.1 式 8-27：一项的 FrameNumWrap。 */
static inline int32_t
VphFrameNumWrap (uint32_t FrameNum, uint32_t MaxFrameNum, uint32_t CurrFrameNum)
{
  if (FrameNum > CurrFrameNum) {
    return (int32_t)FrameNum - (int32_t)MaxFrameNum;
  }
  return (int32_t)FrameNum;
}

/*
 * 8.2.4.1 式 8-28、8-30、8-31：一项里的一场作为短期参考时的 PicNum。SameParity 是"这一场与当前场
 * 同奇偶"，只在当前图是场时有意义：同奇偶取 2 × FrameNumWrap + 1，异奇偶取 2 × FrameNumWrap。
 */
static inline int32_t
VphEntryPicNum (const VPH_DPB_ENTRY *Entry, uint32_t MaxFrameNum, uint32_t CurrFrameNum,
                uint32_t FieldPic, uint32_t SameParity)
{
  int32_t Wrap = VphFrameNumWrap (Entry->FrameNum, MaxFrameNum, CurrFrameNum);

  if (FieldPic == 0u) {
    return Wrap;
  }
  return (2 * Wrap) + ((SameParity != 0u) ? 1 : 0);
}

/* 8.2.4.1 式 8-29、8-32、8-33：一项里的一场作为长期参考时的 LongTermPicNum。 */
static inline int32_t
VphEntryLongTermPicNum (const VPH_DPB_ENTRY *Entry, uint32_t FieldPic, uint32_t SameParity)
{
  if (FieldPic == 0u) {
    return (int32_t)Entry->LongTermFrameIdx;
  }
  return (2 * (int32_t)Entry->LongTermFrameIdx) + ((SameParity != 0u) ? 1 : 0);
}

/* 第 7.4.3 节的 CurrPicNum：帧图取 frame_num，场图取 2 × frame_num + 1。 */
static inline int32_t
VphCurrPicNum (const VPH_SLICE *Slice)
{
  if (Slice->FieldPicFlag != 0u) {
    return (int32_t)(2u * Slice->FrameNum) + 1;
  }
  return (int32_t)Slice->FrameNum;
}

/* 8.2.5.4.1 式 8-39：picNumX。 */
static inline int32_t
VphPicNumX (const VPH_SLICE *Slice, uint32_t DifferenceOfPicNumsMinus1)
{
  return VphCurrPicNum (Slice) - (int32_t)(DifferenceOfPicNumsMinus1 + 1u);
}

/* 移走一项，并修正"上一图那一项"的下标。 */
static inline void
VphDpbRemoveEntry (VPH_DPB *Dpb, uint32_t Index)
{
  if ((Index + 1u) < Dpb->Count) {
    memmove (&Dpb->Entry[Index], &Dpb->Entry[Index + 1u],
             (Dpb->Count - Index - 1u) * sizeof (Dpb->Entry[0]));
  }
  Dpb->Count--;
  if (Dpb->LastEntry > Index) {
    Dpb->LastEntry--;
  }
}

/*
 * 把一项的一场或两场标为不再被参考（第 8.2.5.4 节）。两场都不再被参考即整帧不再被参考
 * （第 8.2.5 节的 NOTE 2），这一项离开参考 DPB。返回 1 表示这一项已移走，此时原下标已指向下一项。
 */
static inline int
VphDpbUnmark (VPH_DPB *Dpb, uint32_t Index, uint32_t Top, uint32_t Bottom)
{
  VPH_DPB_ENTRY *Entry = &Dpb->Entry[Index];

  if (Top != 0u) {
    Entry->TopUsed     = 0u;
    Entry->TopLongTerm = 0u;
  }
  if (Bottom != 0u) {
    Entry->BottomUsed     = 0u;
    Entry->BottomLongTerm = 0u;
  }
  VphEntrySyncLongTerm (Entry);
  if (VphEntryIsUsed (Entry) != 0) {
    return 0;
  }
  VphDpbRemoveEntry (Dpb, Index);
  return 1;
}

/*
 * 8.2.5.4.1：按 PicNum 找短期参考的那一场。帧图时两场同号，找到的是整帧或整个互补参考场对。
 * 找到时写 *Index 与 *Top（1 表示顶场）；找不到返回 0。
 */
static inline int
VphDpbFindShort (const VPH_DPB *Dpb, uint32_t MaxFrameNum, const VPH_SLICE *Slice, int32_t PicNum,
                 uint32_t *Index, uint32_t *Top)
{
  uint32_t I;
  uint32_t TopSame = (Slice->BottomFieldFlag == 0u) ? 1u : 0u; /* 顶场与当前场同奇偶 */

  for (I = 0; I < Dpb->Count; I++) {
    const VPH_DPB_ENTRY *Entry = &Dpb->Entry[I];

    if ((Entry->TopUsed != 0u) && (Entry->TopLongTerm == 0u) &&
        (VphEntryPicNum (Entry, MaxFrameNum, Slice->FrameNum, Slice->FieldPicFlag, TopSame) == PicNum)) {
      *Index = I;
      *Top   = 1u;
      return 1;
    }
    if ((Entry->BottomUsed != 0u) && (Entry->BottomLongTerm == 0u) &&
        (VphEntryPicNum (Entry, MaxFrameNum, Slice->FrameNum, Slice->FieldPicFlag, TopSame ^ 1u) ==
         PicNum)) {
      *Index = I;
      *Top   = 0u;
      return 1;
    }
  }
  return 0;
}

/* 8.2.5.4.2：按 LongTermPicNum 找长期参考的那一场。找不到返回 0。 */
static inline int
VphDpbFindLong (const VPH_DPB *Dpb, const VPH_SLICE *Slice, uint32_t LongTermPicNum, uint32_t *Index,
                uint32_t *Top)
{
  uint32_t I;
  uint32_t TopSame = (Slice->BottomFieldFlag == 0u) ? 1u : 0u;

  for (I = 0; I < Dpb->Count; I++) {
    const VPH_DPB_ENTRY *Entry = &Dpb->Entry[I];

    if ((Entry->TopUsed != 0u) && (Entry->TopLongTerm != 0u) &&
        (VphEntryLongTermPicNum (Entry, Slice->FieldPicFlag, TopSame) == (int32_t)LongTermPicNum)) {
      *Index = I;
      *Top   = 1u;
      return 1;
    }
    if ((Entry->BottomUsed != 0u) && (Entry->BottomLongTerm != 0u) &&
        (VphEntryLongTermPicNum (Entry, Slice->FieldPicFlag, TopSame ^ 1u) ==
         (int32_t)LongTermPicNum)) {
      *Index = I;
      *Top   = 0u;
      return 1;
    }
  }
  return 0;
}

/*
 * 当前场所在的帧在参考 DPB 里的那一项（互补参考场对的第一场那一项），没有时返回 VPH_MAX_DPB。
 *
 * 判据只有两条：表面号相同、本项正好有相反奇偶的那一场（当前是顶场则本项只有底场，反之亦然）。
 * 同一块表面在参考期间不会被分给别的图像，一条被参考的项里也不会有
 * 两场都齐的场对；因此这两条足以认出第一场那一项。
 *
 * 不能用项里存的 FrameNum 认场对：第一场含 MMCO5 时按第 7.4.3 节进 DPB 的 frame_num 记 0，与当前
 * 场的 frame_num 对不上，那样会认不出第一场，第二场于是自己做滑动窗口、另建一项。FrameNum 参数
 * 只在真出现两项同表面时用来挑出对得上的那一项，判定本身不依赖它。
 */
static inline uint32_t
VphDpbPairIndex (const VPH_DPB *Dpb, uint32_t SurfaceIndex, uint32_t FrameNum, uint32_t BottomField)
{
  uint32_t Fallback = VPH_MAX_DPB;
  uint32_t I;

  for (I = 0; I < Dpb->Count; I++) {
    const VPH_DPB_ENTRY *Entry = &Dpb->Entry[I];

    if (Entry->SurfaceIndex != SurfaceIndex) {
      continue;
    }
    if (BottomField == 0u) {
      /* 当前是顶场：第一场是同一帧的底场，本项还没有顶场 */
      if ((Entry->HasBottom == 0u) || (Entry->HasTop != 0u)) {
        continue;
      }
    } else {
      /* 当前是底场：第一场是同一帧的顶场，本项还没有底场 */
      if ((Entry->HasTop == 0u) || (Entry->HasBottom != 0u)) {
        continue;
      }
    }
    if (Entry->FrameNum == FrameNum) {
      return I;
    }
    Fallback = I;
  }
  return Fallback;
}

/*
 * 把一个长期下标从别的图像上收回（第 8.2.5.4.3、8.2.5.4.6 节的首款）：分配了这个下标的帧或互补
 * 参考场对连两场一起标为不再被参考，只有一场分配了的只动那一场。Keep 是"不动"的那一项（本场所在的
 * 帧），没有时给 VPH_MAX_DPB。
 */
static inline void
VphDpbReleaseLongIndex (VPH_DPB *Dpb, uint32_t LongTermFrameIdx, uint32_t Keep)
{
  uint32_t I = 0;

  while (I < Dpb->Count) {
    const VPH_DPB_ENTRY *Entry = &Dpb->Entry[I];
    uint32_t             Top = 0;
    uint32_t             Bottom = 0;

    if ((I != Keep) && (Entry->LongTermFrameIdx == LongTermFrameIdx)) {
      Top    = (Entry->TopLongTerm != 0u) ? 1u : 0u;
      Bottom = (Entry->BottomLongTerm != 0u) ? 1u : 0u;
    }
    if ((Top | Bottom) == 0u) {
      I++;
      continue;
    }
    if (VphDpbUnmark (Dpb, I, Top, Bottom) != 0) {
      continue; /* 这一项已移走，下标已指向下一项 */
    }
    I++;
  }
}

/* 长期下标是否超过当前的 MaxLongTermFrameIdx；"没有长期下标"时全部超过（第 8.2.5.4.4 节）。 */
static inline int
VphLongIdxOverMax (const VPH_DPB *Dpb, uint32_t LongTermFrameIdx)
{
  if (Dpb->HasMaxLongTermFrameIdx == 0u) {
    return 1;
  }
  return (LongTermFrameIdx > Dpb->MaxLongTermFrameIdx) ? 1 : 0;
}

/*
 * 第 7.4.3.3 节：MaxLongTermFrameIdx 为"没有长期下标"时不得有命令 3 或 6，长期下标的取值也不得
 * 超过它。返回 0 表示这个下标不能分配。
 */
static inline int
VphLongTermIdxAllowed (const VPH_DPB *Dpb, uint32_t LongTermFrameIdx)
{
  return (VphLongIdxOverMax (Dpb, LongTermFrameIdx) != 0) ? 0 : 1;
}

/* 参考标记所指的图像找不到、或长期下标不合法时，记下原因行要写的三个值。 */
static inline void
VphInfoMarkError (VPH_PICTURE_INFO *Info, uint32_t Op, int32_t PicNum, uint32_t FrameNum)
{
  Info->ErrorOp       = Op;
  Info->ErrorPicNum   = PicNum;
  Info->ErrorFrameNum = FrameNum;
}

/*
 * 8.2.5.4.1 命令 1：把 picNumX 指的短期参考标为不再被参考。帧图作用于整帧或整个互补参考场对；
 * 场图只作用于那一场，同一帧另一场的标记不变。
 */
static inline int
VphMmco1 (VPH_DPB *Dpb, uint32_t MaxFrameNum, const VPH_SLICE *Slice, uint32_t DifferenceMinus1,
          VPH_PICTURE_INFO *Info)
{
  int32_t  PicNum = VphPicNumX (Slice, DifferenceMinus1);
  uint32_t Index = 0;
  uint32_t Top = 0;

  if (VphDpbFindShort (Dpb, MaxFrameNum, Slice, PicNum, &Index, &Top) == 0) {
    VphInfoMarkError (Info, 1u, PicNum, Slice->FrameNum);
    return VPH_ERR_STATE;
  }
  if (Slice->FieldPicFlag == 0u) {
    (void)VphDpbUnmark (Dpb, Index, 1u, 1u);
  } else {
    (void)VphDpbUnmark (Dpb, Index, Top, Top ^ 1u);
  }
  return VPH_OK;
}

/* 8.2.5.4.2 命令 2：把 long_term_pic_num 指的长期参考标为不再被参考。 */
static inline int
VphMmco2 (VPH_DPB *Dpb, const VPH_SLICE *Slice, uint32_t LongTermPicNum, VPH_PICTURE_INFO *Info)
{
  uint32_t Index = 0;
  uint32_t Top = 0;

  if (VphDpbFindLong (Dpb, Slice, LongTermPicNum, &Index, &Top) == 0) {
    VphInfoMarkError (Info, 2u, (int32_t)LongTermPicNum, Slice->FrameNum);
    return VPH_ERR_STATE;
  }
  if (Slice->FieldPicFlag == 0u) {
    (void)VphDpbUnmark (Dpb, Index, 1u, 1u);
  } else {
    (void)VphDpbUnmark (Dpb, Index, Top, Top ^ 1u);
  }
  return VPH_OK;
}

/*
 * 8.2.5.4.3 命令 3：把 picNumX 指的短期参考记为长期参考，下标取 long_term_frame_idx。这个下标已经
 * 分给别的图像时先收回。picNumX 不得指不存在帧、所指的必须是短期参考（第 8.2.5.4.3 节）。
 */
static inline int
VphMmco3 (VPH_DPB *Dpb, uint32_t MaxFrameNum, const VPH_SLICE *Slice, uint32_t DifferenceMinus1,
          uint32_t LongTermFrameIdx, VPH_PICTURE_INFO *Info)
{
  int32_t        PicNum = VphPicNumX (Slice, DifferenceMinus1);
  uint32_t       Index = 0;
  uint32_t       Top = 0;
  VPH_DPB_ENTRY *Entry;

  if (VphLongTermIdxAllowed (Dpb, LongTermFrameIdx) == 0) {
    VphInfoMarkError (Info, 3u, (int32_t)LongTermFrameIdx, Slice->FrameNum);
    return VPH_ERR_STATE;
  }
  if ((VphDpbFindShort (Dpb, MaxFrameNum, Slice, PicNum, &Index, &Top) == 0) ||
      (Dpb->Entry[Index].NonExisting != 0u)) {
    VphInfoMarkError (Info, 3u, PicNum, Slice->FrameNum);
    return VPH_ERR_STATE;
  }
  VphDpbReleaseLongIndex (Dpb, LongTermFrameIdx, Index);
  /* 收回下标时可能移走了排在这一项之前的项，重新找一遍 */
  if (VphDpbFindShort (Dpb, MaxFrameNum, Slice, PicNum, &Index, &Top) == 0) {
    VphInfoMarkError (Info, 3u, PicNum, Slice->FrameNum);
    return VPH_ERR_STATE;
  }
  Entry = &Dpb->Entry[Index];
  if (Slice->FieldPicFlag == 0u) {
    Entry->TopLongTerm    = 1u;
    Entry->BottomLongTerm = 1u;
  } else if (Top != 0u) {
    Entry->TopLongTerm = 1u;
  } else {
    Entry->BottomLongTerm = 1u;
  }
  Entry->LongTermFrameIdx = LongTermFrameIdx;
  VphEntrySyncLongTerm (Entry);
  return VPH_OK;
}

/*
 * 8.2.5.4.4 命令 4：MaxLongTermFrameIdx 取 max_long_term_frame_idx_plus1 − 1，为 0 时取"没有长期
 * 下标"；下标大于它的长期参考标为不再被参考。
 */
static inline void
VphMmco4 (VPH_DPB *Dpb, uint32_t MaxLongTermFrameIdxPlus1)
{
  uint32_t I = 0;

  Dpb->HasMaxLongTermFrameIdx = (MaxLongTermFrameIdxPlus1 > 0u) ? 1u : 0u;
  Dpb->MaxLongTermFrameIdx    = (MaxLongTermFrameIdxPlus1 > 0u) ? (MaxLongTermFrameIdxPlus1 - 1u) : 0u;
  while (I < Dpb->Count) {
    const VPH_DPB_ENTRY *Entry = &Dpb->Entry[I];
    uint32_t             Top = 0;
    uint32_t             Bottom = 0;

    if (VphLongIdxOverMax (Dpb, Entry->LongTermFrameIdx) != 0) {
      Top    = (Entry->TopLongTerm != 0u) ? 1u : 0u;
      Bottom = (Entry->BottomLongTerm != 0u) ? 1u : 0u;
    }
    if ((Top | Bottom) == 0u) {
      I++;
      continue;
    }
    if (VphDpbUnmark (Dpb, I, Top, Bottom) != 0) {
      continue;
    }
    I++;
  }
}

/*
 * 8.2.5.4.5 命令 5：全部参考标为不再被参考，MaxLongTermFrameIdx 取"没有长期下标"。本张自己不在
 * 参考 DPB 里，随后照第 8.2.5.1 节第 3 步记成短期参考。
 */
static inline void
VphMmco5 (VPH_DPB *Dpb)
{
  Dpb->Count                  = 0;
  Dpb->MaxLongTermFrameIdx    = 0;
  Dpb->HasMaxLongTermFrameIdx = 0;
  Dpb->LastWasRefField        = 0;
  Dpb->LastEntry              = 0;
}

/*
 * 8.2.5.4.6 命令 6：把本张记成长期参考，下标为 long_term_frame_idx。这个下标已经分给别的图像时
 * 那一张先收回；本张是同一场对的第二场、占用者是它的第一场所在的帧时不动（Keep）。本张自己还不
 * 在参考 DPB 里，进 DPB 时才置位。
 */
static inline int
VphMmco6 (VPH_DPB *Dpb, const VPH_SLICE *Slice, uint32_t LongTermFrameIdx, uint32_t Keep,
          uint32_t *CurLongTerm, uint32_t *CurLongTermIdx, VPH_PICTURE_INFO *Info)
{
  if (VphLongTermIdxAllowed (Dpb, LongTermFrameIdx) == 0) {
    VphInfoMarkError (Info, 6u, (int32_t)LongTermFrameIdx, Slice->FrameNum);
    return VPH_ERR_STATE;
  }
  VphDpbReleaseLongIndex (Dpb, LongTermFrameIdx, Keep);
  *CurLongTerm    = 1u;
  *CurLongTermIdx = LongTermFrameIdx;
  return VPH_OK;
}

/*
 * 8.2.5.1 的次序：IDR 清空（在本函数之前做过）、按 long_term_reference_flag 记本张与
 * MaxLongTermFrameIdx；非 IDR 且 adaptive_ref_pic_marking_mode_flag 为 0 时做滑动窗口（8.2.5.3），
 * 为 1 时按码流次序执行 MMCO（8.2.5.4）。*CurLongTerm 报本张自己的标记，进 DPB 时用。
 *
 * 每一张参考图像各做一次标记，场图像也一样：8.2.5.3 首款只豁免滑动窗口，条件是"当前的场是互补
 * 参考场对的第二场、第一场已被标为短期参考"；第一场是长期参考时第二场仍然做滑动窗口，之后按
 * 8.2.5.1 第 3 步记短期参考。MMCO 对任何参考图像都按码流次序执行，第二场不例外（8.2.5.4 的
 * 命令 3、6 作用于单个场；命令 5 作用于全部参考图像）。
 */
static inline int
VphMarkCurrentPicture (VPH_DPB *Dpb, const VPH_SPS *Sps, const VPH_SLICE *Slice,
                       const VPH_MARKING *Marking, uint32_t SurfaceIndex, uint32_t SecondField,
                       uint32_t *CurLongTerm, uint32_t *CurLongTermIdx, VPH_PICTURE_INFO *Info)
{
  uint32_t MaxRef = (Sps->MaxNumRefFrames > 0u) ? Sps->MaxNumRefFrames : 1u;
  uint32_t I;

  *CurLongTerm    = 0u;
  *CurLongTermIdx = 0u;
  if (Slice->IdrPicFlag != 0u) {
    if (Slice->LongTermReferenceFlag != 0u) {
      *CurLongTerm                = 1u;
      Dpb->MaxLongTermFrameIdx    = 0u;
      Dpb->HasMaxLongTermFrameIdx = 1u;
    } else {
      Dpb->MaxLongTermFrameIdx    = 0u;
      Dpb->HasMaxLongTermFrameIdx = 0u;
    }
    return VPH_OK;
  }
  if (Marking->AdaptiveFlag == 0u) {
    uint32_t Pair = VphDpbPairIndex (Dpb, SurfaceIndex, Slice->FrameNum, Slice->BottomFieldFlag);

    /* 8.2.5.3 首款：第二场且第一场已是短期参考时不滑动窗口，本场随之记短期参考 */
    if ((SecondField != 0u) && (Pair < Dpb->Count) &&
        (VphEntryIsShortTerm (&Dpb->Entry[Pair]) != 0)) {
      return VPH_OK;
    }
    if (Dpb->Count >= MaxRef) {
      return VphDpbSlidingWindow (Dpb, VphMaxFrameNum (Sps), Slice->FrameNum);
    }
    return VPH_OK;
  }
  for (I = 0; I < Marking->Count; I++) {
    const VPH_MARKING_CMD *Cmd = &Marking->Cmd[I];
    int                    Rc = VPH_OK;

    switch (Cmd->Op) {
      case 1u:
        Rc = VphMmco1 (Dpb, VphMaxFrameNum (Sps), Slice, Cmd->First, Info);
        break;
      case 2u:
        Rc = VphMmco2 (Dpb, Slice, Cmd->First, Info);
        break;
      case 3u:
        Rc = VphMmco3 (Dpb, VphMaxFrameNum (Sps), Slice, Cmd->First, Cmd->Second, Info);
        break;
      case 4u:
        VphMmco4 (Dpb, Cmd->First);
        break;
      case 5u:
        VphMmco5 (Dpb);
        Info->HasMmco5 = 1u;
        break;
      case 6u:
        Rc = VphMmco6 (Dpb, Slice, Cmd->Second,
                       VphDpbPairIndex (Dpb, SurfaceIndex, Slice->FrameNum, Slice->BottomFieldFlag),
                       CurLongTerm, CurLongTermIdx, Info);
        break;
      default:
        Rc = VPH_ERR_SYNTAX; /* 命令号由 VphReadMarking 查过，走到这里说明命令表不是它读出来的 */
        break;
    }
    if (Rc != VPH_OK) {
      return Rc;
    }
  }
  return VPH_OK;
}

/*
 * 8.2.5.2：frame_num 跳号。对式 7-26 的每个 UnusedShortTermFrameNum 依次做滑动窗口、要一个表面号、
 * 加入一项"不存在帧"（短期参考、两场都用、NonExisting 置位），并把 PrevRefFrameNum 推到它。不存在
 * 帧的两项 POC 记 0（库文档第 160～185 行）。滑不动或取不到表面号时返回错误。
 */
static inline int
VphFillFrameNumGap (VPH_DPB *Dpb, const VPH_SPS *Sps, uint32_t FrameNum, VPH_PICK_SURFACE PickSurface,
                    void *PickCtx, VPH_PICTURE_INFO *Info)
{
  uint32_t MaxFrameNum = VphMaxFrameNum (Sps);
  uint32_t MaxRef = (Sps->MaxNumRefFrames > 0u) ? Sps->MaxNumRefFrames : 1u;
  uint32_t Unused = (Dpb->PrevRefFrameNum + 1u) % MaxFrameNum;

  while (Unused != FrameNum) {
    uint32_t SurfaceIndex = 0;
    VPH_DPB_ENTRY *Entry;
    int            Rc;

    if (Dpb->Count >= MaxRef) {
      Rc = VphDpbSlidingWindow (Dpb, MaxFrameNum, Unused);
      if (Rc != VPH_OK) {
        return Rc;
      }
    }
    if (Dpb->Count >= VPH_MAX_DPB) {
      return VPH_ERR_RANGE;
    }
    if ((PickSurface == NULL) || (PickSurface (PickCtx, Unused, &SurfaceIndex) != VPH_OK) ||
        (SurfaceIndex > 127u)) {
      return VPH_ERR_RANGE;
    }
    Entry = &Dpb->Entry[Dpb->Count];
    memset (Entry, 0, sizeof (*Entry));
    Entry->SurfaceIndex = SurfaceIndex;
    Entry->FrameNum     = Unused;
    Entry->NonExisting  = 1u;
    Entry->HasTop       = 1u;
    Entry->HasBottom    = 1u;
    Entry->TopUsed      = 1u;
    Entry->BottomUsed   = 1u;
    Dpb->Count++;
    if (Info->NewNonExistingCount < VPH_MAX_DPB) {
      Info->NewNonExistingFrameNum[Info->NewNonExistingCount] = Unused;
      Info->NewNonExistingSurface[Info->NewNonExistingCount]  = SurfaceIndex;
      Info->NewNonExistingCount++;
    }
    Dpb->PrevRefFrameNum = Unused;
    Unused               = (Unused + 1u) % MaxFrameNum;
  }
  return VPH_OK;
}

/* 参考 DPB 里仍被参考的表面号，按项的次序写进 Surfaces（调用方的数组至少 VPH_MAX_DPB 项）。 */
static inline uint32_t
VphRefSurfaces (const VPH_DPB *Dpb, uint32_t *Surfaces)
{
  uint32_t I;
  uint32_t N = 0;

  for (I = 0; I < Dpb->Count; I++) {
    if (VphEntryIsUsed (&Dpb->Entry[I]) != 0) {
      Surfaces[N++] = Dpb->Entry[I].SurfaceIndex;
    }
  }
  return N;
}

/* 标记之后不再被参考的表面号：Before 里有、After 里没有。 */
static inline void
VphInfoUnusedSurfaces (VPH_PICTURE_INFO *Info, const uint32_t *Before, uint32_t BeforeCount,
                       const uint32_t *After, uint32_t AfterCount)
{
  uint32_t I;
  uint32_t J;

  for (I = 0; I < BeforeCount; I++) {
    int Still = 0;

    for (J = 0; J < AfterCount; J++) {
      if (After[J] == Before[I]) {
        Still = 1;
        break;
      }
    }
    if ((Still == 0) && (Info->UnusedCount < VPH_MAX_DPB)) {
      Info->UnusedSurface[Info->UnusedCount] = Before[I];
      Info->UnusedCount++;
    }
  }
}

/*
 * 当前场是不是上一图的第二场：上一场已作为参考场进入 DPB、项还在、frame_num 相同、场标志相反。
 * 与 VphIsSecondField 的区别是不要求两场的 IDR 标志相同：IDR 帧可以只让第一场是 IDR 图（第 3.37 节
 * 与第 7.4.1.2.4 节第 8 条，CVPA1_TOSHIBA_B 的 IDR 帧就是这样）；两场都是 IDR 时仍要求 idr_pic_id 相同。
 */
static inline int
VphIsSecondFieldEx (const VPH_DPB *Dpb, const VPH_SLICE *Slice)
{
  if ((Slice->FieldPicFlag == 0u) || (Slice->RefPicFlag == 0u) || (Dpb->LastWasRefField == 0u) ||
      (Dpb->LastFrameNum != Slice->FrameNum) || (Dpb->LastBottomField == Slice->BottomFieldFlag) ||
      (Dpb->LastEntry >= Dpb->Count)) {
    return 0;
  }
  if (((Slice->IdrPicFlag != 0u) && (Dpb->LastWasIdr != 0u)) && (Dpb->LastIdrPicId != Slice->IdrPicId)) {
    return 0;
  }
  return 1;
}

/*
 * 本张进参考 DPB。MergeIndex 是互补参考场对第一场那一项（VphDpbPairIndex 的结果）：给 VPH_MAX_DPB
 * 时另建一项，否则并入那一项。标记过之后第一场那一项可能已离开 DPB（命令 1、2 或命令 5 把它标成
 * 不再被参考），这时第二场另建一项，与 8.2.5.1 第 3 步把本张记成短期参考一致。
 * FrameNum 是存进 DPB 的 frame_num：含 MMCO5 的图像记 0（第 7.4.3 节）。CurLongTerm 是本张自己的
 * 标记（命令 6 或 IDR 的 long_term_reference_flag），本张那一场的长期位随之置位；第一场是长期参考
 * 不使第二场也成长期参考，第二场的标记只看它自己的标记语法。
 */
static inline int
VphDpbAddPicture (VPH_DPB *Dpb, const VPH_SLICE *Slice, uint32_t FrameNum, int32_t Top, int32_t Bottom,
                  uint32_t SurfaceIndex, uint32_t MergeIndex, uint32_t CurLongTerm,
                  uint32_t CurLongTermIdx)
{
  VPH_DPB_ENTRY *Entry;

  if (MergeIndex < Dpb->Count) {
    Entry = &Dpb->Entry[MergeIndex];
  } else {
    if (Dpb->Count >= VPH_MAX_DPB) {
      return VPH_ERR_RANGE;
    }
    Entry = &Dpb->Entry[Dpb->Count];
    memset (Entry, 0, sizeof (*Entry));
    Entry->SurfaceIndex = SurfaceIndex;
    Entry->FrameNum     = FrameNum;
    Dpb->LastEntry      = Dpb->Count;
    Dpb->Count++;
  }
  if (CurLongTerm != 0u) {
    Entry->LongTermFrameIdx = CurLongTermIdx;
    if (Slice->FieldPicFlag == 0u) {
      Entry->TopLongTerm    = 1u;
      Entry->BottomLongTerm = 1u;
    } else if (Slice->BottomFieldFlag == 0u) {
      Entry->TopLongTerm = 1u;
    } else {
      Entry->BottomLongTerm = 1u;
    }
  }
  if (Slice->FieldPicFlag != 0u) {
    if (Slice->BottomFieldFlag == 0u) {
      Entry->HasTop           = 1u;
      Entry->TopFieldOrderCnt = Top;
      Entry->TopUsed          = 1u;
    } else {
      Entry->HasBottom           = 1u;
      Entry->BottomFieldOrderCnt = Bottom;
      Entry->BottomUsed          = 1u;
    }
  } else {
    Entry->HasTop              = 1u;
    Entry->HasBottom           = 1u;
    Entry->TopFieldOrderCnt    = Top;
    Entry->BottomFieldOrderCnt = Bottom;
    Entry->TopUsed             = 1u;
    Entry->BottomUsed          = 1u;
  }
  VphEntrySyncLongTerm (Entry);
  Dpb->LastWasRefField = ((Slice->FieldPicFlag != 0u) && (Slice->RefPicFlag != 0u)) ? 1u : 0u;
  Dpb->LastWasIdr      = (Slice->IdrPicFlag != 0u) ? 1u : 0u;
  Dpb->LastBottomField = Slice->BottomFieldFlag;
  Dpb->LastFrameNum    = Slice->FrameNum;
  Dpb->LastIdrPicId    = Slice->IdrPicId;
  Dpb->PrevRefFrameNum = FrameNum;
  return VPH_OK;
}

/*
 * 新入口：解一张图像，帧图与场图共用。Marking 是这一张图像第一片的命令表（VphParseSliceHeaderEx
 * 读出的那一份），为 NULL 时按"没有自适应标记"处理。处理次序：
 *   1. 推本张的 POC（第 8.2.1 节；上一张含 MMCO5 时 Prev* 已是归零之后的值）；
 *   2. IDR 清空参考 DPB 与"上一条图像"的状态（第 8.2.5.1 节的第 2 步 a），第二场不清；
 *   3. frame_num 跳号（第 8.2.5.2 节），不存在帧经 PickSurface 要表面号；
 *   4. 用加入本张之前的参考 DPB 填三种 DXVA 结构；
 *   5. 参考标记（第 8.2.5.1～8.2.5.4 节）；
 *   6. 含 MMCO5 时把本张的两场 POC 归零、frame_num 记 0（第 8.2.1 节末段、第 7.4.3 节）；
 *   7. 本张进参考 DPB，更新 PrevRefFrameNum；
 *   8. 把本张的输出信息写进 Info。
 * 失败时返回 VPH_ERR_GAP、VPH_ERR_STATE、VPH_ERR_RANGE、VPH_ERR_UNSUPPORTED 或 VPH_ERR_SYNTAX，
 * 原因要写的字段在 Info 里。
 */
static inline int
VphDecodePictureEx (VPH_DPB *Dpb, const VPH_SPS *Sps, const VPH_PPS *Pps, const VPH_SLICE *Slices,
                    uint32_t SliceCount, uint32_t SurfaceIndex, const VPH_MARKING *Marking,
                    VPH_PICK_SURFACE PickSurface, void *PickCtx, DXVA_PicParams_H264 *PicParams,
                    DXVA_Qmatrix_H264 *Qmatrix, DXVA_Slice_H264_Short *SliceShort,
                    VPH_PICTURE_INFO *Info)
{
  VPH_POC_PREV   Prev;
  VPH_POC_RESULT Poc;
  VPH_MARKING    Empty;
  uint32_t       Before[VPH_MAX_DPB];
  uint32_t       After[VPH_MAX_DPB];
  uint32_t       BeforeCount;
  uint32_t       AfterCount;
  uint32_t       SecondField;
  uint32_t       MergeIndex;
  uint32_t       CurLongTerm = 0u;
  uint32_t       CurLongTermIdx = 0u;
  uint32_t       FrameNumToStore;
  uint32_t       I;
  int32_t        Top;
  int32_t        Bottom;
  int            Rc;

  memset (Info, 0, sizeof (*Info));
  if ((SliceCount == 0u) || (SliceCount > VPH_MAX_SLICES)) {
    return VPH_ERR_RANGE;
  }
  /* 出参里先记下本张的 frame_num：后面任何返回码（含取不到表面号、DPB 满）都带着它 */
  Info->FrameNum = Slices[0].FrameNum;
  if ((SurfaceIndex > 127u) || (Pps->NumSliceGroupsMinus1 != 0u) || (VphFormatSupported (Sps) == 0) ||
      (Pps->SpsId != Sps->SpsId)) {
    return VPH_ERR_UNSUPPORTED;
  }
  if ((Sps->FrameHeightInMbs > 65536u) || (Sps->MaxNumRefFrames > VPH_MAX_DPB)) {
    return VPH_ERR_RANGE;
  }
  if (Slices[0].FirstMbInSlice != 0u) {
    return VPH_ERR_SYNTAX;
  }
  for (I = 0; I < SliceCount; I++) {
    if ((Slices[I].PpsId != Pps->PpsId) || (Slices[I].FrameNum != Slices[0].FrameNum) ||
        (Slices[I].FieldPicFlag != Slices[0].FieldPicFlag) ||
        (Slices[I].BottomFieldFlag != Slices[0].BottomFieldFlag) ||
        (Slices[I].IdrPicFlag != Slices[0].IdrPicFlag) ||
        (Slices[I].RefPicFlag != Slices[0].RefPicFlag)) {
      return VPH_ERR_SYNTAX;
    }
  }
  if (Marking == NULL) {
    memset (&Empty, 0, sizeof (Empty));
    Marking = &Empty;
  }
  SecondField = (VphIsSecondFieldEx (Dpb, &Slices[0]) != 0) ? 1u : 0u;

  /* IDR：参考全部清空，POC 的上一条图像从头起（8.2.5.1、8.2.1）；同一帧的第二场不清 */
  if ((Slices[0].IdrPicFlag != 0u) && (SecondField == 0u)) {
    Dpb->Count              = 0;
    Dpb->PrevPicOrderCntMsb = 0;
    Dpb->PrevPicOrderCntLsb = 0;
    Dpb->PrevFrameNum       = 0;
    Dpb->PrevFrameNumOffset = 0;
    Dpb->PrevRefFrameNum    = 0;
    Dpb->HasPrevPicture     = 0;
    Dpb->HasPrevRef         = 0;
    Dpb->LastWasRefField    = 0;
    Dpb->LastWasIdr         = 0;
    Dpb->LastIdrPicId       = 0;
    Dpb->LastEntry          = 0;
  }
  Prev.PrevFrameNum       = Dpb->PrevFrameNum;
  Prev.PrevFrameNumOffset = Dpb->PrevFrameNumOffset;
  Prev.PrevPicOrderCntMsb = Dpb->PrevPicOrderCntMsb;
  Prev.PrevPicOrderCntLsb = Dpb->PrevPicOrderCntLsb;
  Rc = VphComputePocFrom (&Prev, Sps, &Slices[0], &Poc);
  if (Rc != VPH_OK) {
    return Rc;
  }
  if ((Sps->PicOrderCntType == 0u) && (Slices[0].RefPicFlag != 0u)) {
    Dpb->PrevPicOrderCntMsb = Poc.PicOrderCntMsb;
    Dpb->PrevPicOrderCntLsb = Poc.PicLsb;
    Dpb->HasPrevRef         = 1;
  }
  Dpb->PrevFrameNumOffset = Poc.FrameNumOffset;
  Dpb->PrevFrameNum       = Slices[0].FrameNum;
  Dpb->HasPrevPicture     = 1;
  Top                     = Poc.TopFieldOrderCnt;
  Bottom                  = Poc.BottomFieldOrderCnt;
  FrameNumToStore         = Slices[0].FrameNum;

  /* 跳号：IDR 与互补场对的第二场不查（第 7.4.3 节 frame_num 的约束、第 8.2.5.2 节） */
  if ((Slices[0].IdrPicFlag == 0u) && (SecondField == 0u) &&
      (Slices[0].FrameNum != Dpb->PrevRefFrameNum) &&
      (Slices[0].FrameNum != ((Dpb->PrevRefFrameNum + 1u) % VphMaxFrameNum (Sps)))) {
    if (Sps->GapsInFrameNumValueAllowedFlag == 0u) {
      Info->GapFrameNum        = Slices[0].FrameNum;
      Info->GapPrevRefFrameNum = Dpb->PrevRefFrameNum;
      return VPH_ERR_GAP;
    }
    Rc = VphFillFrameNumGap (Dpb, Sps, Slices[0].FrameNum, PickSurface, PickCtx, Info);
    if (Rc != VPH_OK) {
      return Rc;
    }
  }

  BeforeCount = VphRefSurfaces (Dpb, Before);
  VphFillPicParams (Sps, Pps, &Slices[0], Dpb, SurfaceIndex, Top, Bottom, PicParams);
  VphFillQmatrix (Pps, Qmatrix);
  for (I = 0; I < SliceCount; I++) {
    SliceShort[I].BSNALunitDataLocation = (UINT)Slices[I].NalOffset;
    SliceShort[I].SliceBytesInBuffer    = (UINT)Slices[I].NalBytes;
    SliceShort[I].wBadSliceChopping     = 0;
  }
  for (I = 0; I < Dpb->Count; I++) {
    const VPH_DPB_ENTRY *Entry = &Dpb->Entry[I];

    /* 两场都已在 DPB 里才谈得上"一场长期、一场短期"：只进了一场的项，另一场还没有标记 */
    if ((VphEntryIsUsed (Entry) != 0) && (Entry->HasTop != 0u) && (Entry->HasBottom != 0u) &&
        (Entry->TopLongTerm != Entry->BottomLongTerm) && (Info->MixedCount < VPH_MAX_DPB)) {
      Info->MixedFrameNum[Info->MixedCount] = Entry->FrameNum;
      Info->MixedCount++;
    }
  }

  if (Slices[0].RefPicFlag != 0u) {
    Rc = VphMarkCurrentPicture (Dpb, Sps, &Slices[0], Marking, SurfaceIndex, SecondField,
                               &CurLongTerm, &CurLongTermIdx, Info);
    if (Rc != VPH_OK) {
      return Rc;
    }
  }
  /* 含 MMCO5：两场 POC 归零、frame_num 记 0（第 8.2.1 节末段、第 7.4.3 节）。本张照第 8.2.5.1 节
     第 3 步记为短期参考，仍然进入参考 DPB。 */
  if (Info->HasMmco5 != 0u) {
    int32_t Temp;

    if (Slices[0].FieldPicFlag == 0u) {
      Temp = (Top < Bottom) ? Top : Bottom; /* PicOrderCnt( CurrPic )：帧取两场较小值 */
    } else if (Slices[0].BottomFieldFlag == 0u) {
      Temp = Top;                           /* 顶场取自己的 TopFieldOrderCnt */
    } else {
      Temp = Bottom;                        /* 底场取自己的 BottomFieldOrderCnt */
    }
    Top    -= Temp;
    Bottom -= Temp;
    FrameNumToStore         = 0u;
    Dpb->PrevPicOrderCntMsb = 0;
    /* 第 8.2.1.1 节：上一张含 MMCO5 且不是底场时，prevPicOrderCntLsb 取归零之后的 TopFieldOrderCnt */
    Dpb->PrevPicOrderCntLsb =
        ((Slices[0].FieldPicFlag != 0u) && (Slices[0].BottomFieldFlag != 0u)) ? 0 : Top;
    Dpb->PrevFrameNum       = 0;
    Dpb->PrevFrameNumOffset = 0;
    Dpb->PrevRefFrameNum    = 0;
  }

  /* 第二场并入第一场那一项；标记之后那一项可能已离开 DPB，这时另建一项 */
  MergeIndex = (SecondField != 0u) ?
      VphDpbPairIndex (Dpb, SurfaceIndex, Slices[0].FrameNum, Slices[0].BottomFieldFlag) : VPH_MAX_DPB;
  if (Slices[0].RefPicFlag != 0u) {
    Rc = VphDpbAddPicture (Dpb, &Slices[0], FrameNumToStore, Top, Bottom, SurfaceIndex, MergeIndex,
                           CurLongTerm, CurLongTermIdx);
    if (Rc != VPH_OK) {
      return Rc;
    }
  }
  AfterCount = VphRefSurfaces (Dpb, After);
  VphInfoUnusedSurfaces (Info, Before, BeforeCount, After, AfterCount);
  Dpb->FeedbackNumber++;

  Info->TopFieldOrderCnt    = Top;
  Info->BottomFieldOrderCnt = Bottom;
  Info->RefPic              = Slices[0].RefPicFlag;
  Info->Idr                 = Slices[0].IdrPicFlag;
  Info->NoOutputOfPriorPics = Slices[0].NoOutputOfPriorPicsFlag;
  Info->SecondField         = SecondField;
  return VPH_OK;
}

/*
 * 把一帧的各片从整段码流里取出，排成这一帧自己的码流缓冲。DXVA 的约定（与 MPP 的 H.264 解码送给 VDPU381 的
 * 码流相同）：缓冲里只有当前图像的片，每片以三字节起始码 00 00 01 开头，片按片表次序首尾相接。解码单元从缓冲起点
 * 按起始码自己逐个解析，不读片表的位置，所以缓冲里不能有别的图像的片。
 *
 * Slices 是 VphDecodePicture 填好的片表，位置与长度按 Data 计（长度含起始码）。每片拷贝从 NAL 头到这一片
 * 末尾的字节，前面换成 00 00 01；四字节起始码多出的零字节不拷贝。Out 为空时只把需要的字节数写进 *OutBytes，
 * 不改片表；Out 非空时写缓冲，并把片表的 BSNALunitDataLocation 与 SliceBytesInBuffer 改为在 Out 里的位置与
 * 长度。片的位置不在 Data 内、不以起始码开头或 NAL 为空时返回 VPH_ERR_SYNTAX；Cap 不够时返回 VPH_ERR_SMALL。
 * 先核对全部片、再写，失败时 Out 与片表都不改。
 */
static inline int
VphPackPicture (const uint8_t *Data, size_t Bytes, DXVA_Slice_H264_Short *Slices, uint32_t SliceCount,
                uint8_t *Out, size_t Cap, size_t *OutBytes)
{
  size_t   Header[VPH_MAX_SLICES];
  size_t   Total = 0u;
  size_t   Pos = 0u;
  uint32_t I;

  *OutBytes = 0u;
  if ((SliceCount == 0u) || (SliceCount > VPH_MAX_SLICES)) {
    return VPH_ERR_RANGE;
  }
  for (I = 0u; I < SliceCount; I++) {
    size_t Loc = (size_t)Slices[I].BSNALunitDataLocation;
    size_t End = Loc + (size_t)Slices[I].SliceBytesInBuffer;

    if ((End > Bytes) || ((Loc + 4u) > End) || (Data[Loc] != 0u) || (Data[Loc + 1u] != 0u)) {
      return VPH_ERR_SYNTAX;
    }
    if (Data[Loc + 2u] == 1u) {
      Header[I] = Loc + 3u;
    } else if ((Data[Loc + 2u] == 0u) && (Data[Loc + 3u] == 1u) && ((Loc + 5u) <= End)) {
      Header[I] = Loc + 4u;
    } else {
      return VPH_ERR_SYNTAX;
    }
    Total += 3u + (End - Header[I]);
  }
  *OutBytes = Total;
  if (Out == NULL) {
    return VPH_OK;
  }
  if (Total > Cap) {
    *OutBytes = 0u;
    return VPH_ERR_SMALL;
  }
  for (I = 0u; I < SliceCount; I++) {
    size_t End = (size_t)Slices[I].BSNALunitDataLocation + (size_t)Slices[I].SliceBytesInBuffer;
    size_t Nal = End - Header[I];

    Out[Pos] = 0u;
    Out[Pos + 1u] = 0u;
    Out[Pos + 2u] = 1u;
    memcpy (Out + Pos + 3u, Data + Header[I], Nal);
    Slices[I].BSNALunitDataLocation = (UINT)Pos;
    Slices[I].SliceBytesInBuffer    = (UINT)(3u + Nal);
    Pos += 3u + Nal;
  }
  return VPH_OK;
}

/* ---- 单段 NAL 的入口 --------------------------------------------------------------------------------------------- */

/*
 * 从一段 NAL（Data 从 NAL 头第一个字节起，到 NAL 末尾）解析。三个入口都先去防竞争字节，
 * 再调用对应的解析函数，出错码就是它的；Rbsp 是调用方给的临时缓冲，容量须不小于 Bytes。
 * 按 id 存参数集表的调用方用它们逐段解析：同一段码流里可以有多个 SPS 与多个 PPS。
 */
static inline int
VphParseSpsNal (const uint8_t *Data, size_t Bytes, uint8_t *Rbsp, size_t RbspCap, VPH_SPS *Sps)
{
  size_t   RbspBytes = 0u;
  VPH_BITS R;
  int      Rc;

  if ((Data == NULL) || (Bytes < 2u) || (Rbsp == NULL)) {
    return VPH_ERR_TRUNC;
  }
  Rc = VphUnescape (Data + 1u, Bytes - 1u, Rbsp, RbspCap, &RbspBytes);
  if (Rc != VPH_OK) {
    return Rc;
  }
  VphBitsInit (&R, Rbsp, RbspBytes);
  return VphParseSps (&R, Sps);
}

/* 同上，PPS。Sps 是同一 PPS 所属的 SPS（缩放表回退要用它）。 */
static inline int
VphParsePpsNal (const uint8_t *Data, size_t Bytes, uint8_t *Rbsp, size_t RbspCap,
                const VPH_SPS *Sps, VPH_PPS *Pps)
{
  size_t   RbspBytes = 0u;
  VPH_BITS R;
  int      Rc;

  if ((Data == NULL) || (Bytes < 2u) || (Rbsp == NULL)) {
    return VPH_ERR_TRUNC;
  }
  Rc = VphUnescape (Data + 1u, Bytes - 1u, Rbsp, RbspCap, &RbspBytes);
  if (Rc != VPH_OK) {
    return Rc;
  }
  VphBitsInit (&R, Rbsp, RbspBytes);
  return VphParsePps (&R, Sps, Pps);
}

/* 同上，片头。NalOffset、NalBytes 是这一片在整段码流里的位置与长度，原样写进 VPH_SLICE。 */
static inline int
VphParseSliceHeaderNal (const uint8_t *Data, size_t Bytes, uint8_t *Rbsp, size_t RbspCap,
                        const VPH_SPS *Sps, const VPH_PPS *Pps, uint32_t NalOffset,
                        uint32_t NalBytes, VPH_SLICE *Slice)
{
  size_t   RbspBytes = 0u;
  VPH_BITS R;
  int      Rc;

  if ((Data == NULL) || (Bytes < 2u) || (Rbsp == NULL)) {
    return VPH_ERR_TRUNC;
  }
  Rc = VphUnescape (Data + 1u, Bytes - 1u, Rbsp, RbspCap, &RbspBytes);
  if (Rc != VPH_OK) {
    return Rc;
  }
  VphBitsInit (&R, Rbsp, RbspBytes);
  return VphParseSliceHeader (&R, Sps, Pps, Data[0], NalOffset, NalBytes, Slice);
}

/* 同上，新入口：另把参考标记的整份命令表读进 Marking。 */
static inline int
VphParseSliceHeaderNalEx (const uint8_t *Data, size_t Bytes, uint8_t *Rbsp, size_t RbspCap,
                          const VPH_SPS *Sps, const VPH_PPS *Pps, uint32_t NalOffset,
                          uint32_t NalBytes, VPH_SLICE *Slice, VPH_MARKING *Marking)
{
  size_t   RbspBytes = 0u;
  VPH_BITS R;
  int      Rc;

  if ((Data == NULL) || (Bytes < 2u) || (Rbsp == NULL)) {
    return VPH_ERR_TRUNC;
  }
  Rc = VphUnescape (Data + 1u, Bytes - 1u, Rbsp, RbspCap, &RbspBytes);
  if (Rc != VPH_OK) {
    return Rc;
  }
  VphBitsInit (&R, Rbsp, RbspBytes);
  return VphParseSliceHeaderEx (&R, Sps, Pps, Data[0], NalOffset, NalBytes, Slice, Marking);
}

#endif /* VDECPROBE_H264_H */
