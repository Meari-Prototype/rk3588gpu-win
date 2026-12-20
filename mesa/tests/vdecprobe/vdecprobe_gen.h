/*
 * gpu-win/mesa/tests/vdecprobe/vdecprobe_gen.h：解码探针的 H.264 码流生成（纯逻辑）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 用途：生成探针自己解的两段码流，期望输出在电脑上就算得出来，不依赖编码器：
 *   - 关键帧：Baseline、CAVLC、每个宏块都是 I_PCM（I 片的 mb_type 25），样本取自图样；
 *   - P 帧：整帧每个宏块都跳过（mb_skip_run 等于宏块数），解码器按零运动矢量复制参考帧，
 *     因此期望输出与关键帧逐字节相同。
 * 两段都带 SPS 与 PPS，参数集与片之间用四字节起始码分隔。片数据按 H.264 的防竞争字节
 * 规则写：两个 0x00 之后出现 0x03 以下的值时插入一个 0x03。
 *
 * 参数集的固定取值：profile_idc 66（Baseline）、CAVLC（entropy_coding_mode_flag 0）、
 * level_idc 40、frame_mbs_only_flag 1、direct_8x8_inference_flag 1、poc 类型 2、
 * MaxFrameNum 16（frame_num 4 位）、1 个参考帧。deblocking_filter_control_present_flag
 * 置 1，片头的 disable_deblocking_filter_idc 写 1（不做去块），让 P 帧的跳过宏块与原样
 * 复制的关键帧比较不受滤波影响。
 *
 * 尺寸：宽必须是 16 的倍数，高必须是偶数；编码高度向上取整到 16 行，多出的行在 SPS 里用
 * frame_crop_bottom_offset 裁掉（4:2:0 的 CropUnitY 为 2，即以两行为单位）。
 *
 * 防竞争字节在写入时处理，因此生成的字节数比宏块样本多，不能按样本数推算缓冲大小：
 * 先用 Buf = NULL 调一次取得需要的字节数，再按该数分配并生成。
 *
 * 文件末尾另有 MF 向量的源图样（vdecvecgen 交给系统编码器的输入）与按宏块比对输出的函数：
 * vdecvecgen 用它出输入、核对参照解码，探针在 H.264 向量比对失败时用它找出解错的宏块。
 * 最后是 vdecvecgen -mp4 短片与浏览器测试页共用的显示图样（VpgClipLuma）与按宏块比对。
 *
 * 本文件只有纯函数，不调系统接口，由 vdecprobe_test 在电脑上单测；探针与单测两处都
 * 以 /W4 /WX 编译，函数写成 static inline 以免未用到时报未使用函数。
 */

#ifndef VDECPROBE_GEN_H
#define VDECPROBE_GEN_H

#include <stddef.h>
#include <stdint.h>

#define VPG_START_CODE_BYTES 4u

enum {
  VPG_OK       = 0,
  VPG_ERR_DIM  = 1, /* 尺寸不满足上面的约束 */
  VPG_ERR_SMALL = 2 /* 缓冲不够；Len 仍给出需要的字节数 */
};

/* 一帧的参数集与尺寸。MbWidth、MbHeight 是宏块列数与按 16 行对齐后的行数。 */
typedef struct {
  uint32_t Width;
  uint32_t Height;
  uint32_t CodedHeight;
  uint32_t MbWidth;
  uint32_t MbHeight;
  uint32_t MbCount;
  uint32_t CropBottomOffset; /* 以两行为单位 */
} VPG_SEQ;

/* 写码流的游标。Acc 保存还没写满一字节的位，ZeroRun 是已写出的连续 0x00 个数。 */
typedef struct {
  uint8_t *Buf;      /* NULL 时只计字节数，不检查 Cap */
  size_t   Cap;
  size_t   Len;
  uint32_t Acc;
  unsigned AccBits;
  unsigned ZeroRun;
  int      Escape;   /* 片数据里为 1；起始码与 NAL 头为 0 */
  int      Overflow;
} VPG_WRITER;

static inline void
VpgInit (VPG_WRITER *W, uint8_t *Buf, size_t Cap)
{
  W->Buf       = Buf;
  W->Cap       = Cap;
  W->Len       = 0;
  W->Acc       = 0;
  W->AccBits   = 0;
  W->ZeroRun   = 0;
  W->Escape    = 0;
  W->Overflow  = 0;
}

/* 写一个字节。溢出时只置标志，Len 继续累计，调用方据此得到需要的总长度。 */
static inline void
VpgStore (VPG_WRITER *W, uint8_t B)
{
  if (W->Buf != NULL) {
    if (W->Len < W->Cap) {
      W->Buf[W->Len] = B;
    } else {
      W->Overflow = 1;
    }
  }
  W->Len++;
}

/* 写一个片数据字节，必要时先插入防竞争字节 0x03。 */
static inline void
VpgEmit (VPG_WRITER *W, uint8_t B)
{
  if ((W->Escape != 0) && (W->ZeroRun >= 2u) && (B <= 3u)) {
    VpgStore (W, 0x03u);
    W->ZeroRun = 0;
  }
  VpgStore (W, B);
  if (B == 0) {
    W->ZeroRun++;
  } else {
    W->ZeroRun = 0;
  }
}

/* 按高位在前写 Count 位，Count 不超过 32。 */
static inline void
VpgPutBits (VPG_WRITER *W, uint32_t Value, unsigned Count)
{
  while (Count != 0) {
    Count--;
    W->Acc = (W->Acc << 1) | ((Value >> Count) & 1u);
    W->AccBits++;
    if (W->AccBits == 8) {
      VpgEmit (W, (uint8_t)(W->Acc & 0xFFu));
      W->Acc     = 0;
      W->AccBits = 0;
    }
  }
}

/* 无符号指数哥伦布：`Count` 个 0 之后接 `Count + 1` 位的值。 */
static inline void
VpgPutUe (VPG_WRITER *W, uint32_t Value)
{
  uint32_t Code = Value + 1u;
  unsigned Prefix = 0;
  uint32_t Rest = Code;

  while (Rest > 1u) {
    Rest >>= 1;
    Prefix++;
  }
  VpgPutBits (W, 1u, Prefix + 1u);
  VpgPutBits (W, Code, Prefix);
}

/* 有符号指数哥伦布：正数 v 编码为 2v - 1，其余（含 0）编码为 -2v。 */
static inline void
VpgPutSe (VPG_WRITER *W, int32_t Value)
{
  uint32_t Code;

  if (Value <= 0) {
    Code = (uint32_t)(-2 * (int64_t)Value);
  } else {
    Code = (uint32_t)(2 * (int64_t)Value - 1);
  }
  VpgPutUe (W, Code);
}

/* 补 0 到字节边界（I_PCM 的 pcm_alignment_zero_bit）。 */
static inline void
VpgAlignmentZeros (VPG_WRITER *W)
{
  while (W->AccBits != 0) {
    VpgPutBits (W, 0u, 1);
  }
}

/* rbsp_trailing_bits：一个停止位 1，再补 0 到字节边界。 */
static inline void
VpgTrailingBits (VPG_WRITER *W)
{
  VpgPutBits (W, 1u, 1);
  VpgAlignmentZeros (W);
}

/* 写四字节起始码与 NAL 头，之后写的字节都经过防竞争处理。 */
static inline void
VpgBeginNal (VPG_WRITER *W, uint8_t Header)
{
  W->Escape = 0;
  VpgStore (W, 0);
  VpgStore (W, 0);
  VpgStore (W, 0);
  VpgStore (W, 1);
  VpgStore (W, Header);
  W->Escape  = 1;
  W->ZeroRun = 0;
}

static inline int
VpgEndNal (VPG_WRITER *W)
{
  W->Escape  = 0;
  W->ZeroRun = 0;
  return (W->Overflow != 0) ? VPG_ERR_SMALL : VPG_OK;
}

static inline int
VpgSeqInit (VPG_SEQ *Seq, uint32_t Width, uint32_t Height)
{
  uint32_t CodedHeight;

  if ((Width == 0) || (Height == 0) || ((Width % 16u) != 0) || ((Height % 2u) != 0)) {
    return VPG_ERR_DIM;
  }
  if ((Width > 4096u) || (Height > 4096u)) {
    return VPG_ERR_DIM;
  }
  CodedHeight = (Height + 15u) & ~15u;
  Seq->Width            = Width;
  Seq->Height           = Height;
  Seq->CodedHeight      = CodedHeight;
  Seq->MbWidth          = Width / 16u;
  Seq->MbHeight         = CodedHeight / 16u;
  Seq->MbCount          = Seq->MbWidth * Seq->MbHeight;
  Seq->CropBottomOffset = (CodedHeight - Height) / 2u;
  return VPG_OK;
}

/*
 * 图样：亮度是 x + 2y 的平滑渐变，另有一个 32x32 的方块，每帧右移 8 像素（第 0 帧在
 * x = 16 起）。色度各用一组渐变。方块只用于产生一块高对比的平坦区域，解码结果只按
 * 字节比较，不显示。
 */
static inline uint8_t
VpgLumaSample (uint32_t X, uint32_t Y, uint32_t Frame)
{
  uint32_t BlockX = 16u + 8u * Frame;

  if ((Frame < 8u) && (X >= BlockX) && (X < BlockX + 32u) && (Y >= 16u) && (Y < 48u)) {
    return 0xE0u;
  }
  return (uint8_t)((X + 2u * Y) & 0xFFu);
}

static inline uint8_t
VpgChromaU (uint32_t X, uint32_t Y)
{
  return (uint8_t)((0x40u + X + 2u * Y) & 0xFFu);
}

static inline uint8_t
VpgChromaV (uint32_t X, uint32_t Y)
{
  return (uint8_t)((0xC0u + 2u * X + Y) & 0xFFu);
}

/* SPS：profile 66、level 40、poc 类型 2、1 个参考帧、只编码帧；高不是 16 的倍数时裁剪。 */
static inline void
VpgWriteSps (VPG_WRITER *W, const VPG_SEQ *Seq)
{
  VpgBeginNal (W, 0x67u); /* nal_ref_idc 3、type 7 */
  VpgPutBits (W, 66u, 8);
  VpgPutBits (W, 0u, 8);  /* constraint_set0..5 与 two reserved bits 全 0 */
  VpgPutBits (W, 40u, 8);
  VpgPutUe (W, 0u);       /* seq_parameter_set_id */
  VpgPutUe (W, 0u);       /* log2_max_frame_num_minus4：frame_num 4 位 */
  VpgPutUe (W, 2u);       /* pic_order_cnt_type：不用 POC 类型 0 的字段 */
  VpgPutUe (W, 1u);       /* max_num_ref_frames */
  VpgPutBits (W, 0u, 1);  /* gaps_in_frame_num_value_allowed_flag */
  VpgPutUe (W, Seq->MbWidth - 1u);
  VpgPutUe (W, Seq->MbHeight - 1u);
  VpgPutBits (W, 1u, 1);  /* frame_mbs_only_flag */
  VpgPutBits (W, 1u, 1);  /* direct_8x8_inference_flag */
  if (Seq->CropBottomOffset != 0u) {
    VpgPutBits (W, 1u, 1); /* frame_cropping_flag */
    VpgPutUe (W, 0u);      /* left */
    VpgPutUe (W, 0u);      /* right */
    VpgPutUe (W, 0u);      /* top */
    VpgPutUe (W, Seq->CropBottomOffset);
  } else {
    VpgPutBits (W, 0u, 1);
  }
  VpgPutBits (W, 0u, 1);  /* vui_parameters_present_flag */
  VpgTrailingBits (W);
  VpgEndNal (W);
}

/* PPS：CAVLC、按缺省 1 个参考、不做加权预测、带去块控制、不做约束帧内预测。 */
static inline void
VpgWritePps (VPG_WRITER *W, const VPG_SEQ *Seq)
{
  (void)Seq;
  VpgBeginNal (W, 0x68u); /* nal_ref_idc 3、type 8 */
  VpgPutUe (W, 0u);       /* pic_parameter_set_id */
  VpgPutUe (W, 0u);       /* seq_parameter_set_id */
  VpgPutBits (W, 0u, 1);  /* entropy_coding_mode_flag：CAVLC */
  VpgPutBits (W, 0u, 1);  /* bottom_field_pic_order_in_frame_present_flag */
  VpgPutUe (W, 0u);       /* num_slice_groups_minus1 */
  VpgPutUe (W, 0u);       /* num_ref_idx_l0_default_active_minus1 */
  VpgPutUe (W, 0u);       /* num_ref_idx_l1_default_active_minus1 */
  VpgPutBits (W, 0u, 1);  /* weighted_pred_flag */
  VpgPutBits (W, 0u, 2);  /* weighted_bipred_idc */
  VpgPutSe (W, 0);        /* pic_init_qp_minus26 */
  VpgPutSe (W, 0);        /* pic_init_qs_minus26 */
  VpgPutSe (W, 0);        /* chroma_qp_index_offset */
  VpgPutBits (W, 1u, 1);  /* deblocking_filter_control_present_flag */
  VpgPutBits (W, 0u, 1);  /* constrained_intra_pred_flag */
  VpgPutBits (W, 0u, 1);  /* redundant_pic_cnt_present_flag */
  VpgTrailingBits (W);
  VpgEndNal (W);
}

/* 一个 I_PCM 宏块：mb_type 25，对齐到字节边界后按光栅次序写 256 个亮度样本与两组色度。 */
static inline void
VpgWritePcmMacroblock (VPG_WRITER *W, uint32_t MbX, uint32_t MbY)
{
  uint32_t X;
  uint32_t Y;

  VpgPutUe (W, 25u);
  VpgAlignmentZeros (W);
  for (Y = 0; Y < 16u; Y++) {
    for (X = 0; X < 16u; X++) {
      VpgPutBits (W, VpgLumaSample (MbX * 16u + X, MbY * 16u + Y, 0u), 8);
    }
  }
  for (Y = 0; Y < 8u; Y++) {
    for (X = 0; X < 8u; X++) {
      VpgPutBits (W, VpgChromaU (MbX * 8u + X, MbY * 8u + Y), 8);
    }
  }
  for (Y = 0; Y < 8u; Y++) {
    for (X = 0; X < 8u; X++) {
      VpgPutBits (W, VpgChromaV (MbX * 8u + X, MbY * 8u + Y), 8);
    }
  }
}

/* 关键帧的片头（IDR、I 片、frame_num 0、不去块）与片数据。 */
static inline void
VpgWriteKeyframeSlice (VPG_WRITER *W, const VPG_SEQ *Seq)
{
  uint32_t MbX;
  uint32_t MbY;

  VpgBeginNal (W, 0x65u); /* nal_ref_idc 3、type 5（IDR） */
  VpgPutUe (W, 0u);       /* first_mb_in_slice */
  VpgPutUe (W, 2u);       /* slice_type：I */
  VpgPutUe (W, 0u);       /* pic_parameter_set_id */
  VpgPutBits (W, 0u, 4);  /* frame_num */
  VpgPutUe (W, 0u);       /* idr_pic_id */
  VpgPutBits (W, 0u, 1);  /* no_output_of_prior_pics_flag */
  VpgPutBits (W, 0u, 1);  /* long_term_reference_flag */
  VpgPutSe (W, 0);        /* slice_qp_delta */
  VpgPutUe (W, 1u);       /* disable_deblocking_filter_idc */
  for (MbY = 0; MbY < Seq->MbHeight; MbY++) {
    for (MbX = 0; MbX < Seq->MbWidth; MbX++) {
      VpgWritePcmMacroblock (W, MbX, MbY);
    }
  }
  VpgTrailingBits (W);
  VpgEndNal (W);
}

/* 全跳过 P 帧的片头（P 片、frame_num 1、不用修改参考表、不去块）与片数据。 */
static inline void
VpgWriteSkipSlice (VPG_WRITER *W, const VPG_SEQ *Seq)
{
  VpgBeginNal (W, 0x41u); /* nal_ref_idc 2、type 1（非 IDR 片） */
  VpgPutUe (W, 0u);       /* first_mb_in_slice */
  VpgPutUe (W, 0u);       /* slice_type：P */
  VpgPutUe (W, 0u);       /* pic_parameter_set_id */
  VpgPutBits (W, 1u, 4);  /* frame_num = 1 */
  VpgPutBits (W, 0u, 1);  /* num_ref_idx_active_override_flag */
  VpgPutBits (W, 0u, 1);  /* ref_pic_list_modification_flag_l0 */
  VpgPutBits (W, 0u, 1);  /* adaptive_ref_pic_marking_mode_flag */
  VpgPutSe (W, 0);        /* slice_qp_delta */
  VpgPutUe (W, 1u);       /* disable_deblocking_filter_idc */
  VpgPutUe (W, Seq->MbCount); /* mb_skip_run：整帧都跳过 */
  VpgTrailingBits (W);
  VpgEndNal (W);
}

/*
 * 生成一段流：SPS、PPS、一个片。Skip 非 0 时片是全跳过 P 帧，否则是 I_PCM 关键帧。
 * Buf 为 NULL 时只计需要的字节数；Len 总会给出这次生成的字节数。
 */
static inline int
VpgWriteStream (const VPG_SEQ *Seq, int Skip, uint8_t *Buf, size_t Cap, size_t *Len)
{
  VPG_WRITER W;
  int Rc;

  VpgInit (&W, Buf, Cap);
  VpgWriteSps (&W, Seq);
  VpgWritePps (&W, Seq);
  if (Skip != 0) {
    VpgWriteSkipSlice (&W, Seq);
  } else {
    VpgWriteKeyframeSlice (&W, Seq);
  }
  Rc = VpgEndNal (&W);
  if (Len != NULL) {
    *Len = W.Len;
  }
  return Rc;
}

static inline int
VpgBuildKeyframe (const VPG_SEQ *Seq, uint8_t *Buf, size_t Cap, size_t *Len)
{
  return VpgWriteStream (Seq, 0, Buf, Cap, Len);
}

static inline int
VpgBuildSkip (const VPG_SEQ *Seq, uint8_t *Buf, size_t Cap, size_t *Len)
{
  return VpgWriteStream (Seq, 1, Buf, Cap, Len);
}

/* ---- MF 向量的源图样 -------------------------------------------------------------------------------------------- */

/*
 * vdecvecgen 交给系统编码器的输入，vdecprobe_vectors.h 的各段都由它编出。亮度是平滑渐变：起点 32，水平方向
 * 增加 160 级、竖直方向增加 48 级；另有一个 32x32、亮度 235 的方块，左上角在 (32 + 8 × (Frame % 8), 96)。
 * 色度整帧一个值：Cb = 96 + (Frame × 4) % 32，Cr = 160 − (Frame × 4) % 32。Frame 是显示顺序的帧号，即交给
 * 编码器的次序。图样只用于生成与比对，不显示。
 */
#define VPG_VEC_BLOCK       32u
#define VPG_VEC_BLOCK_Y     96u
#define VPG_VEC_BLOCK_LUMA  235u

/*
 * 按宏块比对时一个宏块允许的亮度平均绝对差。这组向量的正常解码（系统解码器，QP 19～26）每个宏块不超过 2，
 * 解错的宏块在几十以上（系统解码器解不出关键帧时整帧输出 16，平均差约 120）。
 */
#define VPG_VEC_MB_LIMIT    8u

static inline uint8_t
VpgVecLuma (uint32_t X, uint32_t Y, uint32_t Width, uint32_t Height, uint32_t Frame)
{
  uint32_t BlockX = 32u + (Frame % 8u) * 8u;

  if ((X >= BlockX) && (X < BlockX + VPG_VEC_BLOCK) && (Y >= VPG_VEC_BLOCK_Y) &&
      (Y < VPG_VEC_BLOCK_Y + VPG_VEC_BLOCK)) {
    return (uint8_t)VPG_VEC_BLOCK_LUMA;
  }
  return (uint8_t)((32u + (X * 160u) / (Width - 1u) + (Y * 48u) / (Height - 1u)) & 0xFFu);
}

static inline uint8_t
VpgVecCb (uint32_t Frame)
{
  return (uint8_t)(96u + (Frame * 4u) % 32u);
}

static inline uint8_t
VpgVecCr (uint32_t Frame)
{
  return (uint8_t)(160u - (Frame * 4u) % 32u);
}

/* 按宏块比对的结果。宏块号按光栅次序，没有超限的宏块时 FirstBad 与 LastBad 为 0xFFFFFFFF。 */
typedef struct {
  uint32_t MbCount;   /* 比对的宏块数 */
  uint32_t Bad;       /* 平均绝对差超过 Limit 的宏块数 */
  uint32_t FirstBad;
  uint32_t LastBad;
  uint32_t Worst;     /* 最大的平均绝对差 */
  uint32_t WorstMb;   /* 最大平均绝对差所在的宏块号 */
} VPG_VEC_DIFF;

/*
 * 一帧亮度与源图样逐宏块比：每个 16x16 宏块的平均绝对差（差的和除以 256，向下取整）。Y 是亮度平面的第 0 行，
 * Stride 是行距。Width 与 Height 是图样的尺寸，必须是 16 的倍数且不小于 16；否则 MbCount 为 0、不比对。
 */
static inline void
VpgVecLumaDiff (const uint8_t *Y, size_t Stride, uint32_t Width, uint32_t Height, uint32_t Frame, uint32_t Limit,
                VPG_VEC_DIFF *Out)
{
  uint32_t MbW = Width / 16u;
  uint32_t MbH = Height / 16u;
  uint32_t Mb;

  Out->MbCount = 0u;
  Out->Bad = 0u;
  Out->FirstBad = 0xFFFFFFFFu;
  Out->LastBad = 0xFFFFFFFFu;
  Out->Worst = 0u;
  Out->WorstMb = 0u;
  if ((Width < 16u) || (Height < 16u) || ((Width % 16u) != 0u) || ((Height % 16u) != 0u)) {
    return;
  }
  Out->MbCount = MbW * MbH;
  for (Mb = 0u; Mb < Out->MbCount; Mb++) {
    uint32_t X0 = (Mb % MbW) * 16u;
    uint32_t Y0 = (Mb / MbW) * 16u;
    uint32_t Sum = 0u;
    uint32_t Mean;
    uint32_t Dy;
    uint32_t Dx;

    for (Dy = 0u; Dy < 16u; Dy++) {
      const uint8_t *Row = Y + (size_t)(Y0 + Dy) * Stride;

      for (Dx = 0u; Dx < 16u; Dx++) {
        uint32_t Got = Row[X0 + Dx];
        uint32_t Want = VpgVecLuma (X0 + Dx, Y0 + Dy, Width, Height, Frame);

        Sum += (Got > Want) ? (Got - Want) : (Want - Got);
      }
    }
    Mean = Sum / 256u;
    if (Mean > Out->Worst) {
      Out->Worst = Mean;
      Out->WorstMb = Mb;
    }
    if (Mean > Limit) {
      Out->Bad++;
      if (Out->FirstBad == 0xFFFFFFFFu) {
        Out->FirstBad = Mb;
      }
      Out->LastBad = Mb;
    }
  }
}

/* ---- 短片与测试页的图样 ----------------------------------------------------------------------------------------- */

/*
 * vdecvecgen -mp4 写的短片（H.264、HEVC、AV1 三种编码同一图样）与浏览器测试页的画布都画这一种图样，它在开发板
 * 的屏幕上显示，因此按 docs/testing/display-safety.md 的防闪烁规则设计：
 *   - 背景是静止的慢速渐变：亮度 32 + X·160/(W-1) + Y·48/(H-1)（整数除法），取值 32～240，每帧相同；
 *   - 唯一变化的是一个 Block×Block（32×32）、亮度 235 的方块，上边缘在 BlockY，左边缘
 *     Block + (Frame·Step) % (W - 2·Block)：每帧右移 Step 像素，走完行程回到左边缘；
 *   - 色度由调用方取中性值（NV12 取 128，画布取 rgb(v,v,v)），没有颜色变化。
 * 相邻两帧只有方块的新旧位置不同：平移时 2·Step·Block 个像素，回绕或循环时 2·Block·Block 个像素（2048），都远小于
 * "边长超过 64 像素的区域"（4096 个像素），任何 1 秒内大面积变化为 0 次。方块是边长不超过 64 像素的小标记。
 * 参数只能改尺寸、方块位置与速度，改不出别的画面；W 必须大于 2·Block，H 必须大于 1。
 */
#define VPG_CLIP_BLOCK_LUMA 235u

/* 背景的亮度，与帧号无关。 */
static inline uint8_t
VpgClipBackground (uint32_t X, uint32_t Y, uint32_t W, uint32_t H)
{
  return (uint8_t)((32u + (X * 160u) / (W - 1u) + (Y * 48u) / (H - 1u)) & 0xFFu);
}

/* 第 Frame 帧方块左边缘的 X。 */
static inline uint32_t
VpgClipBlockX (uint32_t Frame, uint32_t W, uint32_t Block, uint32_t Step)
{
  return Block + (Frame * Step) % (W - 2u * Block);
}

/* 第 Frame 帧 (X, Y) 一点的亮度。 */
static inline uint8_t
VpgClipLuma (uint32_t X, uint32_t Y, uint32_t Frame, uint32_t W, uint32_t H, uint32_t Block, uint32_t BlockY,
             uint32_t Step)
{
  uint32_t BlockX = VpgClipBlockX (Frame, W, Block, Step);

  if ((X >= BlockX) && (X < BlockX + Block) && (Y >= BlockY) && (Y < BlockY + Block)) {
    return (uint8_t)VPG_CLIP_BLOCK_LUMA;
  }
  return VpgClipBackground (X, Y, W, H);
}

/*
 * 解码出的一帧亮度与短片图样逐宏块比，口径同 VpgVecLumaDiff：每个 16x16 宏块的平均绝对差（差的和除以 256，向下
 * 取整），超过 Limit 的宏块计入 Bad。Y 是亮度平面的第 0 行，Stride 是行距；W 与 H 必须是 16 的倍数且不小于 16，
 * 否则 MbCount 为 0、不比对。
 */
static inline void
VpgClipLumaDiff (const uint8_t *Y, size_t Stride, uint32_t W, uint32_t H, uint32_t Frame, uint32_t Block,
                 uint32_t BlockY, uint32_t Step, uint32_t Limit, VPG_VEC_DIFF *Out)
{
  uint32_t MbW = W / 16u;
  uint32_t Mb;

  Out->MbCount = 0u;
  Out->Bad = 0u;
  Out->FirstBad = 0xFFFFFFFFu;
  Out->LastBad = 0xFFFFFFFFu;
  Out->Worst = 0u;
  Out->WorstMb = 0u;
  if ((W < 16u) || (H < 16u) || ((W % 16u) != 0u) || ((H % 16u) != 0u)) {
    return;
  }
  Out->MbCount = MbW * (H / 16u);
  for (Mb = 0u; Mb < Out->MbCount; Mb++) {
    uint32_t X0 = (Mb % MbW) * 16u;
    uint32_t Y0 = (Mb / MbW) * 16u;
    uint32_t Sum = 0u;
    uint32_t Mean;
    uint32_t Dy;
    uint32_t Dx;

    for (Dy = 0u; Dy < 16u; Dy++) {
      const uint8_t *Row = Y + (size_t)(Y0 + Dy) * Stride;

      for (Dx = 0u; Dx < 16u; Dx++) {
        uint32_t Got = Row[X0 + Dx];
        uint32_t Want = VpgClipLuma (X0 + Dx, Y0 + Dy, Frame, W, H, Block, BlockY, Step);

        Sum += (Got > Want) ? (Got - Want) : (Want - Got);
      }
    }
    Mean = Sum / 256u;
    if (Mean > Out->Worst) {
      Out->Worst = Mean;
      Out->WorstMb = Mb;
    }
    if (Mean > Limit) {
      Out->Bad++;
      if (Out->FirstBad == 0xFFFFFFFFu) {
        Out->FirstBad = Mb;
      }
      Out->LastBad = Mb;
    }
  }
}

#endif /* VDECPROBE_GEN_H */
