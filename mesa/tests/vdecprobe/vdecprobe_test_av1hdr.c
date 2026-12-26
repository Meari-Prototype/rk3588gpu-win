/*
 * gpu-win/mesa/tests/vdecprobe/vdecprobe_test_av1hdr.c：AV1 帧头组：位写入器与序列头、帧头前半、帧头后半、tile 组构造与单测
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 从 vdecprobe_test.c 原样搬出（只做去 static、原型进 vdecprobe_test_priv.h、调整包含）。组入口 VdtRunAv1Hdr 按拆分前
 * main 的次序调用本组用例，由 vdecprobe_test.c 的 main 调用。
 *
 * 覆盖 AV1 位写入器、序列头、帧头前半与后半、tile 组的拼装与解回核对，以及 profile、单色、
 * 截断、order hint 与 tile 起止、长度、数量各条拒绝。跨分片使用的 AV1_WRITER、AV1_SEQ_SPEC、
 * AV1_FRAME_SPEC、AV1_TAIL 与各构造器原型放在 vdecprobe_test_priv.h。
 */
#include "vdecprobe_test_priv.h"

static void
Av1WInit (AV1_WRITER *W, uint8_t *Data, size_t Cap)
{
  memset (Data, 0, Cap);
  W->Data     = Data;
  W->Cap      = Cap;
  W->BitPos   = 0u;
  W->Overflow = 0;
}

void
Av1WPutBits (AV1_WRITER *W, uint32_t Value, unsigned N)
{
  unsigned I;

  for (I = 0u; I < N; I++) {
    if ((W->BitPos >> 3) >= W->Cap) {
      W->Overflow = 1;
      return;
    }
    if (((Value >> (N - 1u - I)) & 1u) != 0u) {
      W->Data[W->BitPos >> 3] |= (uint8_t)(0x80u >> (W->BitPos & 7u));
    }
    W->BitPos++;
  }
}

/* uvlc() 的写法：值加 1 之后去掉最高的 1，前面的 0 个数与剩下的位数相同。 */
static void
Av1WPutUvlc (AV1_WRITER *W, uint32_t Value)
{
  uint32_t V = Value + 1u;
  unsigned Bits = 0u;

  while ((V >> Bits) != 1u) {
    Bits++;
  }
  Av1WPutBits (W, 0u, Bits);
  Av1WPutBits (W, V, Bits + 1u);
}

/* 按规范 5.5 拼一段完整的序列头载荷（不带 OBU 头）。没列出的开关取本文件的定值：
   order hint 7 位、filter intra 与 intra edge 开、superres、CDEF、LR 都开。 */
size_t
Av1SeqBuild (uint8_t *Buf, size_t Cap, const AV1_SEQ_SPEC *S)
{
  AV1_WRITER W;
  uint32_t Level = 4u;   /* 8 级以下没有 seq_tier 位 */

  Av1WInit (&W, Buf, Cap);
  Av1WPutBits (&W, S->Profile, 3u);
  Av1WPutBits (&W, 0u, 1u);                  /* still_picture */
  Av1WPutBits (&W, S->Reduced, 1u);          /* reduced_still_picture_header */
  if (S->Reduced != 0u) {
    Av1WPutBits (&W, Level, 5u);             /* seq_level_idx[0] */
  } else {
    Av1WPutBits (&W, S->Timing, 1u);         /* timing_info_present_flag */
    if (S->Timing != 0u) {
      Av1WPutBits (&W, 1u, 32u);             /* num_units_in_display_tick */
      Av1WPutBits (&W, 30u, 32u);            /* time_scale */
      Av1WPutBits (&W, 1u, 1u);              /* equal_picture_interval */
      Av1WPutUvlc (&W, 1u);                  /* num_ticks_per_picture_minus_1 */
      Av1WPutBits (&W, 1u, 1u);              /* decoder_model_info_present_flag */
      Av1WPutBits (&W, 23u, 5u);             /* buffer_delay_length_minus_1，n = 24 */
      Av1WPutBits (&W, 1u, 32u);             /* num_units_in_decoding_tick */
      Av1WPutBits (&W, 8u, 5u);              /* buffer_removal_time_length_minus_1 */
      Av1WPutBits (&W, 8u, 5u);              /* frame_presentation_time_length_minus_1 */
    }
    Av1WPutBits (&W, S->Timing, 1u);         /* initial_display_delay_present_flag */
    Av1WPutBits (&W, (S->Timing != 0u) ? 1u : 0u, 5u);  /* operating_points_cnt_minus_1 */
    Av1WPutBits (&W, 0u, 12u);               /* operating_point_idc[0] */
    Av1WPutBits (&W, (S->Timing != 0u) ? 8u : Level, 5u);  /* seq_level_idx[0] */
    if (S->Timing != 0u) {
      Av1WPutBits (&W, 1u, 1u);              /* seq_tier[0]（级 8 以上才有） */
      Av1WPutBits (&W, 1u, 1u);              /* decoder_model_present_for_this_op[0] */
      Av1WPutBits (&W, 0x123456u, 24u);      /* decoder_buffer_delay[0] */
      Av1WPutBits (&W, 0x654321u, 24u);      /* encoder_buffer_delay[0] */
      Av1WPutBits (&W, 1u, 1u);              /* low_delay_mode_flag[0] */
      Av1WPutBits (&W, 1u, 1u);              /* initial_display_delay_present_for_this_op[0] */
      Av1WPutBits (&W, 0u, 4u);              /* initial_display_delay_minus_1[0] */
      Av1WPutBits (&W, 0x100u, 12u);         /* operating_point_idc[1] */
      Av1WPutBits (&W, 0u, 5u);              /* seq_level_idx[1] */
      Av1WPutBits (&W, 0u, 1u);              /* decoder_model_present_for_this_op[1] */
      Av1WPutBits (&W, 0u, 1u);              /* initial_display_delay_present_for_this_op[1] */
    }
  }
  Av1WPutBits (&W, 11u, 4u);                 /* frame_width_bits_minus_1 */
  Av1WPutBits (&W, 11u, 4u);                 /* frame_height_bits_minus_1 */
  Av1WPutBits (&W, S->Width - 1u, 12u);      /* max_frame_width_minus_1 */
  Av1WPutBits (&W, S->Height - 1u, 12u);     /* max_frame_height_minus_1 */
  if (S->Reduced == 0u) {
    Av1WPutBits (&W, S->FrameIds, 1u);       /* frame_id_numbers_present_flag */
    if (S->FrameIds != 0u) {
      Av1WPutBits (&W, 0u, 4u);              /* delta_frame_id_length_minus_2，2 位 */
      Av1WPutBits (&W, 0u, 3u);              /* additional_frame_id_length_minus_1，1 位 */
    }
  }
  Av1WPutBits (&W, 0u, 1u);                  /* use_128x128_superblock */
  Av1WPutBits (&W, 1u, 1u);                  /* enable_filter_intra */
  Av1WPutBits (&W, 1u, 1u);                  /* enable_intra_edge_filter */
  if (S->Reduced == 0u) {
    Av1WPutBits (&W, 1u, 1u);                /* enable_interintra_compound */
    Av1WPutBits (&W, 1u, 1u);                /* enable_masked_compound */
    Av1WPutBits (&W, 1u, 1u);                /* enable_warped_motion */
    Av1WPutBits (&W, 0u, 1u);                /* enable_dual_filter */
    Av1WPutBits (&W, 1u, 1u);                /* enable_order_hint */
    Av1WPutBits (&W, 1u, 1u);                /* enable_jnt_comp */
    Av1WPutBits (&W, 1u, 1u);                /* enable_ref_frame_mvs */
    Av1WPutBits (&W, 1u, 1u);                /* seq_choose_screen_content_tools */
    Av1WPutBits (&W, 1u, 1u);                /* seq_choose_integer_mv */
    Av1WPutBits (&W, 6u, 3u);                /* order_hint_bits_minus_1，7 位 */
  }
  Av1WPutBits (&W, 1u, 1u);                  /* enable_superres */
  Av1WPutBits (&W, 1u, 1u);                  /* enable_cdef */
  Av1WPutBits (&W, 1u, 1u);                  /* enable_restoration */

  /* color_config()：profile 0 的 4:2:0。8 位带颜色描述，10 位不带（三个字段取「未指定」）。 */
  Av1WPutBits (&W, (S->BitDepth == 10u) ? 1u : 0u, 1u);   /* high_bitdepth */
  Av1WPutBits (&W, S->Mono, 1u);                          /* mono_chrome */
  Av1WPutBits (&W, (S->BitDepth == 10u) ? 0u : 1u, 1u);   /* color_description_present_flag */
  if (S->BitDepth != 10u) {
    Av1WPutBits (&W, 1u, 8u);                            /* color_primaries = BT.709 */
    Av1WPutBits (&W, 13u, 8u);                           /* transfer_characteristics = sRGB */
    Av1WPutBits (&W, 6u, 8u);                            /* matrix_coefficients = BT.601 */
  }
  Av1WPutBits (&W, (S->BitDepth == 10u) ? 1u : 0u, 1u);   /* color_range */
  if (S->Mono == 0u) {
    Av1WPutBits (&W, (S->BitDepth == 10u) ? 0u : 2u, 2u); /* chroma_sample_position */
  }
  if (S->Mono == 0u) {
    Av1WPutBits (&W, (S->BitDepth == 10u) ? 1u : 0u, 1u); /* separate_uv_delta_q */
  }
  Av1WPutBits (&W, S->FilmGrain, 1u);                     /* film_grain_params_present */
  if (W.Overflow != 0) {
    return 0u;
  }
  /* trailing_bits：补一个 1，其余位已是 0。 */
  Av1WPutBits (&W, 1u, 1u);
  if (W.Overflow != 0) {
    return 0u;
  }
  return (W.BitPos + 7u) / 8u;
}

/* 序列头：位写入器拼的 8 位、10 位、带 timing 与 decoder model 的三段、只帧内帧的
   简化头，以及 profile、单色、截断与类型不对的各条拒绝。 */
static void
TestAv1SequenceHeader (void)
{
  uint8_t Buf[256];
  VPA_SEQ_HEADER Seq;
  VPA_OBU Obu;
  size_t N;
  int Ok = 1;
  int Rc;

  g_why[0] = '\0';
  {
    static const AV1_SEQ_SPEC k_eight = { 0u, 8u, 0u, 1u, 0u, 0u, 352u, 288u, 0u };

    N = Av1SeqBuild (Buf, sizeof (Buf), &k_eight);
    Ok = ExpectU32 ("8-bit payload bytes", (uint32_t)(N > 0u), 1u);
    Rc = VpaSeqHeaderParse (Buf, N, &Seq);
    Ok = Ok && ExpectU32 ("8-bit rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("8-bit profile", Seq.SeqProfile, 0u);
    Ok = Ok && ExpectU32 ("8-bit still picture", Seq.StillPicture, 0u);
    Ok = Ok && ExpectU32 ("8-bit reduced", Seq.ReducedStillPictureHeader, 0u);
    Ok = Ok && ExpectU32 ("8-bit timing", Seq.TimingInfoPresent, 0u);
    Ok = Ok && ExpectU32 ("8-bit decoder model", Seq.DecoderModelInfoPresent, 0u);
    Ok = Ok && ExpectU32 ("8-bit operating points", Seq.OperatingPointsCntMinus1, 0u);
    Ok = Ok && ExpectU32 ("8-bit level", Seq.SeqLevelIdx[0], 4u);
    Ok = Ok && ExpectU32 ("8-bit tier", Seq.SeqTier[0], 0u);
    Ok = Ok && ExpectU32 ("8-bit width bits", Seq.FrameWidthBits, 12u);
    Ok = Ok && ExpectU32 ("8-bit height bits", Seq.FrameHeightBits, 12u);
    Ok = Ok && ExpectU32 ("8-bit width", Seq.MaxFrameWidth, 352u);
    Ok = Ok && ExpectU32 ("8-bit height", Seq.MaxFrameHeight, 288u);
    Ok = Ok && ExpectU32 ("8-bit frame id numbers", Seq.FrameIdNumbersPresent, 0u);
    Ok = Ok && ExpectU32 ("8-bit 128x128 superblock", Seq.Use128x128Superblock, 0u);
    Ok = Ok && ExpectU32 ("8-bit filter intra", Seq.EnableFilterIntra, 1u);
    Ok = Ok && ExpectU32 ("8-bit intra edge", Seq.EnableIntraEdgeFilter, 1u);
    Ok = Ok && ExpectU32 ("8-bit interintra compound", Seq.EnableInterintraCompound, 1u);
    Ok = Ok && ExpectU32 ("8-bit masked compound", Seq.EnableMaskedCompound, 1u);
    Ok = Ok && ExpectU32 ("8-bit warped motion", Seq.EnableWarpedMotion, 1u);
    Ok = Ok && ExpectU32 ("8-bit dual filter", Seq.EnableDualFilter, 0u);
    Ok = Ok && ExpectU32 ("8-bit order hint", Seq.EnableOrderHint, 1u);
    Ok = Ok && ExpectU32 ("8-bit jnt comp", Seq.EnableJntComp, 1u);
    Ok = Ok && ExpectU32 ("8-bit ref frame mvs", Seq.EnableRefFrameMvs, 1u);
    Ok = Ok && ExpectU32 ("8-bit screen tools", Seq.SeqForceScreenContentTools, 2u);
    Ok = Ok && ExpectU32 ("8-bit integer mv", Seq.SeqForceIntegerMv, 2u);
    Ok = Ok && ExpectU32 ("8-bit order hint bits", Seq.OrderHintBits, 7u);
    Ok = Ok && ExpectU32 ("8-bit superres", Seq.EnableSuperres, 1u);
    Ok = Ok && ExpectU32 ("8-bit cdef", Seq.EnableCdef, 1u);
    Ok = Ok && ExpectU32 ("8-bit restoration", Seq.EnableRestoration, 1u);
    Ok = Ok && ExpectU32 ("8-bit bit depth", Seq.BitDepth, 8u);
    Ok = Ok && ExpectU32 ("8-bit mono", Seq.MonoChrome, 0u);
    Ok = Ok && ExpectU32 ("8-bit color description", Seq.ColorDescriptionPresent, 1u);
    Ok = Ok && ExpectU32 ("8-bit primaries", Seq.ColorPrimaries, 1u);
    Ok = Ok && ExpectU32 ("8-bit transfer", Seq.TransferCharacteristics, 13u);
    Ok = Ok && ExpectU32 ("8-bit matrix", Seq.MatrixCoefficients, 6u);
    Ok = Ok && ExpectU32 ("8-bit range", Seq.ColorRange, 0u);
    Ok = Ok && ExpectU32 ("8-bit subsampling x", Seq.SubsamplingX, 1u);
    Ok = Ok && ExpectU32 ("8-bit subsampling y", Seq.SubsamplingY, 1u);
    Ok = Ok && ExpectU32 ("8-bit chroma sample position", Seq.ChromaSamplePosition, 2u);
    Ok = Ok && ExpectU32 ("8-bit separate uv delta q", Seq.SeparateUvDeltaQ, 0u);
    Ok = Ok && ExpectU32 ("8-bit film grain", Seq.FilmGrainParamsPresent, 1u);
    Ok = Ok && ExpectU32 ("8-bit no error", (uint32_t)(Seq.Err.Field == NULL), 1u);
    Expect ("av1-seq-8bit", Ok);
  }

  {
    static const AV1_SEQ_SPEC k_ten = { 0u, 10u, 0u, 0u, 0u, 0u, 640u, 360u, 0u };

    N = Av1SeqBuild (Buf, sizeof (Buf), &k_ten);
    Rc = VpaSeqHeaderParse (Buf, N, &Seq);
    Ok = ExpectU32 ("10-bit rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("10-bit depth", Seq.BitDepth, 10u);
    Ok = Ok && ExpectU32 ("10-bit mono", Seq.MonoChrome, 0u);
    Ok = Ok && ExpectU32 ("10-bit width", Seq.MaxFrameWidth, 640u);
    Ok = Ok && ExpectU32 ("10-bit height", Seq.MaxFrameHeight, 360u);
    Ok = Ok && ExpectU32 ("10-bit color description", Seq.ColorDescriptionPresent, 0u);
    Ok = Ok && ExpectU32 ("10-bit primaries unspecified", Seq.ColorPrimaries, 2u);
    Ok = Ok && ExpectU32 ("10-bit transfer unspecified", Seq.TransferCharacteristics, 2u);
    Ok = Ok && ExpectU32 ("10-bit matrix unspecified", Seq.MatrixCoefficients, 2u);
    Ok = Ok && ExpectU32 ("10-bit range", Seq.ColorRange, 1u);
    Ok = Ok && ExpectU32 ("10-bit subsampling x", Seq.SubsamplingX, 1u);
    Ok = Ok && ExpectU32 ("10-bit subsampling y", Seq.SubsamplingY, 1u);
    Ok = Ok && ExpectU32 ("10-bit chroma sample position", Seq.ChromaSamplePosition, 0u);
    Ok = Ok && ExpectU32 ("10-bit separate uv delta q", Seq.SeparateUvDeltaQ, 1u);
    Ok = Ok && ExpectU32 ("10-bit film grain", Seq.FilmGrainParamsPresent, 0u);
    Expect ("av1-seq-10bit", Ok);
  }

  {
    static const AV1_SEQ_SPEC k_timing = { 0u, 8u, 0u, 0u, 1u, 0u, 352u, 288u, 0u };

    N = Av1SeqBuild (Buf, sizeof (Buf), &k_timing);
    Rc = VpaSeqHeaderParse (Buf, N, &Seq);
    Ok = ExpectU32 ("timing rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("timing present", Seq.TimingInfoPresent, 1u);
    Ok = Ok && ExpectU32 ("display tick", Seq.NumUnitsInDisplayTick, 1u);
    Ok = Ok && ExpectU32 ("time scale", Seq.TimeScale, 30u);
    Ok = Ok && ExpectU32 ("equal picture interval", Seq.EqualPictureInterval, 1u);
    Ok = Ok && ExpectU32 ("ticks per picture", Seq.NumTicksPerPicture, 2u);
    Ok = Ok && ExpectU32 ("decoder model present", Seq.DecoderModelInfoPresent, 1u);
    Ok = Ok && ExpectU32 ("buffer delay length", Seq.BufferDelayLengthMinus1, 23u);
    Ok = Ok && ExpectU32 ("decoding tick", Seq.NumUnitsInDecodingTick, 1u);
    Ok = Ok && ExpectU32 ("removal time length", Seq.BufferRemovalTimeLengthMinus1, 8u);
    Ok = Ok && ExpectU32 ("presentation time length",
                          Seq.FramePresentationTimeLengthMinus1, 8u);
    Ok = Ok && ExpectU32 ("initial display delay present", Seq.InitialDisplayDelayPresent, 1u);
    Ok = Ok && ExpectU32 ("two operating points", Seq.OperatingPointsCntMinus1, 1u);
    Ok = Ok && ExpectU32 ("op0 level", Seq.SeqLevelIdx[0], 8u);
    Ok = Ok && ExpectU32 ("op0 tier", Seq.SeqTier[0], 1u);
    Ok = Ok && ExpectU32 ("op0 decoder model", Seq.DecoderModelPresent[0], 1u);
    Ok = Ok && ExpectU32 ("op0 decoder buffer delay", Seq.DecoderBufferDelay[0], 0x123456u);
    Ok = Ok && ExpectU32 ("op0 encoder buffer delay", Seq.EncoderBufferDelay[0], 0x654321u);
    Ok = Ok && ExpectU32 ("op0 low delay", Seq.LowDelayMode[0], 1u);
    Ok = Ok && ExpectU32 ("op0 initial display delay", Seq.InitialDisplayDelay[0], 1u);
    Ok = Ok && ExpectU32 ("op1 idc", Seq.OperatingPointIdc[1], 0x100u);
    Ok = Ok && ExpectU32 ("op1 level", Seq.SeqLevelIdx[1], 0u);
    Ok = Ok && ExpectU32 ("op1 tier", Seq.SeqTier[1], 0u);
    Ok = Ok && ExpectU32 ("op1 decoder model", Seq.DecoderModelPresent[1], 0u);
    Ok = Ok && ExpectU32 ("op1 initial display delay", Seq.InitialDisplayDelay[1], 0u);
    Ok = Ok && ExpectU32 ("timing width", Seq.MaxFrameWidth, 352u);
    Expect ("av1-seq-timing", Ok);
  }

  {
    static const AV1_SEQ_SPEC k_reduced = { 0u, 8u, 0u, 1u, 0u, 1u, 66u, 66u, 0u };

    N = Av1SeqBuild (Buf, sizeof (Buf), &k_reduced);
    Rc = VpaSeqHeaderParse (Buf, N, &Seq);
    Ok = ExpectU32 ("reduced rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("reduced flag", Seq.ReducedStillPictureHeader, 1u);
    Ok = Ok && ExpectU32 ("reduced level", Seq.SeqLevelIdx[0], 4u);
    Ok = Ok && ExpectU32 ("reduced order hint bits", Seq.OrderHintBits, 0u);
    Ok = Ok && ExpectU32 ("reduced screen tools", Seq.SeqForceScreenContentTools, 2u);
    Ok = Ok && ExpectU32 ("reduced integer mv", Seq.SeqForceIntegerMv, 2u);
    Ok = Ok && ExpectU32 ("reduced frame id numbers", Seq.FrameIdNumbersPresent, 0u);
    Ok = Ok && ExpectU32 ("reduced width", Seq.MaxFrameWidth, 66u);
    Ok = Ok && ExpectU32 ("reduced height", Seq.MaxFrameHeight, 66u);
    Ok = Ok && ExpectU32 ("reduced film grain", Seq.FilmGrainParamsPresent, 1u);
    Expect ("av1-seq-reduced", Ok);
  }

  /* 范围外与截断：各条拒绝写原因、字段、取值与位偏移。 */
  {
    static const AV1_SEQ_SPEC k_p1 = { 1u, 8u, 0u, 0u, 0u, 0u, 352u, 288u, 0u };
    static const AV1_SEQ_SPEC k_p2 = { 2u, 10u, 0u, 0u, 0u, 0u, 352u, 288u, 0u };
    static const AV1_SEQ_SPEC k_mono = { 0u, 8u, 1u, 0u, 0u, 0u, 352u, 288u, 0u };

    N = Av1SeqBuild (Buf, sizeof (Buf), &k_p1);
    Rc = VpaSeqHeaderParse (Buf, N, &Seq);
    Ok = ExpectU32 ("profile 1 rc", (uint32_t)Rc, (uint32_t)VPA_ERR_PROFILE);
    Ok = Ok && ExpectAv1Str ("profile 1 field", Seq.Err.Field, "seq_profile");
    Ok = Ok && ExpectU32 ("profile 1 value", Seq.Err.Value, 1u);
    Ok = Ok && ExpectU32 ("profile 1 pos", (uint32_t)Seq.Err.Pos, 3u);

    N = Av1SeqBuild (Buf, sizeof (Buf), &k_p2);
    Rc = VpaSeqHeaderParse (Buf, N, &Seq);
    Ok = Ok && ExpectU32 ("profile 2 rc", (uint32_t)Rc, (uint32_t)VPA_ERR_PROFILE);
    Ok = Ok && ExpectU32 ("profile 2 value", Seq.Err.Value, 2u);

    N = Av1SeqBuild (Buf, sizeof (Buf), &k_mono);
    Rc = VpaSeqHeaderParse (Buf, N, &Seq);
    Ok = Ok && ExpectU32 ("mono rc", (uint32_t)Rc, (uint32_t)VPA_ERR_MONO);
    Ok = Ok && ExpectAv1Str ("mono field", Seq.Err.Field, "mono_chrome");
    Ok = Ok && ExpectU32 ("mono value", Seq.Err.Value, 1u);

    /* 截断：完整载荷 13 个字节；只给 1 个字节时在 operating_points_cnt_minus_1 处读不下去。 */
    {
      static const AV1_SEQ_SPEC k_trunc = { 0u, 8u, 0u, 0u, 0u, 0u, 352u, 288u, 0u };

      N = Av1SeqBuild (Buf, sizeof (Buf), &k_trunc);
      Ok = Ok && ExpectU32 ("short full bytes", (uint32_t)(N > 1u), 1u);
      Rc = VpaSeqHeaderParse (Buf, 1u, &Seq);
      Ok = Ok && ExpectU32 ("short rc", (uint32_t)Rc, (uint32_t)VPA_ERR_TRUNC);
      Ok = Ok && ExpectAv1Str ("short field", Seq.Err.Field,
                               "operating_points_cnt_minus_1");
      Ok = Ok && ExpectU32 ("short pos", (uint32_t)Seq.Err.Pos, 7u);
    }

    /* 截断在 max_frame_height_minus_1 中间：原因必须写这一项，不能被后面的
       frame_id_numbers_present_flag 覆盖。7 个字节给到第 56 位，这一项从第 49 位起要 12 位。 */
    {
      static const AV1_SEQ_SPEC k_trunc = { 0u, 8u, 0u, 0u, 0u, 0u, 352u, 288u, 0u };

      N = Av1SeqBuild (Buf, sizeof (Buf), &k_trunc);
      Ok = Ok && ExpectU32 ("height trunc full bytes", (uint32_t)(N > 7u), 1u);
      Rc = VpaSeqHeaderParse (Buf, 7u, &Seq);
      Ok = Ok && ExpectU32 ("height trunc rc", (uint32_t)Rc, (uint32_t)VPA_ERR_TRUNC);
      Ok = Ok && ExpectAv1Str ("height trunc field", Seq.Err.Field,
                               "max_frame_height_minus_1");
      Ok = Ok && ExpectU32 ("height trunc pos", (uint32_t)Seq.Err.Pos, 49u);
    }

    /* uvlc 的 32 个前导 0：值加 1 溢出 32 位，按范围外拒绝，位置停在读过的 32 位之后。 */
    {
      VPA_BITS Bits;

      memset (Buf, 0, 8u);
      VpaBitsInit (&Bits, Buf, 8u);
      Bits.Field = "uvlc";
      Ok = Ok && ExpectU32 ("uvlc 32 zeros value", VpaBitsUvlc (&Bits), 0u);
      Ok = Ok && ExpectU32 ("uvlc 32 zeros rc", (uint32_t)Bits.Err,
                            (uint32_t)VPA_ERR_RANGE);
      Ok = Ok && ExpectU32 ("uvlc 32 zeros pos", (uint32_t)Bits.BitPos, 32u);
      Ok = Ok && ExpectAv1Str ("uvlc 32 zeros field", Bits.Field, "uvlc");
    }
    Expect ("av1-seq-reject", Ok);
  }

  /* 类型不是序列头的 OBU：按原因拒绝，不读载荷。 */
  {
    uint8_t ObuBuf[16];

    memset (ObuBuf, 0, sizeof (ObuBuf));
    ObuBuf[0] = (uint8_t)(VPA_OBU_FRAME << 3);
    Rc = VpaObuNext (ObuBuf, 1u, 0u, &Obu, &N);
    Ok = ExpectU32 ("seq obu walk", (uint32_t)Rc, (uint32_t)VPA_OK);
    Rc = VpaSeqHeaderFromObu (&Obu, &Seq);
    Ok = Ok && ExpectU32 ("seq obu type rc", (uint32_t)Rc, (uint32_t)VPA_ERR_OBU);
    Ok = Ok && ExpectAv1Str ("seq obu type field", Seq.Err.Field, "obu.obu_type");
    Ok = Ok && ExpectU32 ("seq obu type value", Seq.Err.Value, (uint32_t)VPA_OBU_FRAME);
    Expect ("av1-seq-obu-type", Ok);
  }
}

/* 按规范 5.9.2 拼一段非压缩头，写到本段读到的最后一位，再补 trailing_bits。
   序列头给出各可选段是否出现；规格里没列出的开关按 0 写。 */
size_t
Av1FrameBuild (uint8_t *Buf, size_t Cap, const VPA_SEQ_HEADER *Seq,
               const AV1_FRAME_SPEC *S)
{
  AV1_WRITER W;
  uint32_t FrameType;
  uint32_t ShowFrame;
  uint32_t FrameIsIntra;
  uint32_t ErrorResilient;
  uint32_t SizeOverride;
  uint32_t AllowScreen;
  uint32_t ForceInteger;
  uint32_t Refresh;
  uint32_t I;

  Av1WInit (&W, Buf, Cap);
  FrameType = (Seq->ReducedStillPictureHeader != 0u) ? VPA_FRAME_TYPE_KEY : S->FrameType;
  ShowFrame = (Seq->ReducedStillPictureHeader != 0u) ? 1u : S->ShowFrame;
  FrameIsIntra = ((FrameType == VPA_FRAME_TYPE_INTRA_ONLY) ||
                  (FrameType == VPA_FRAME_TYPE_KEY)) ? 1u : 0u;
  SizeOverride = (FrameType == VPA_FRAME_TYPE_SWITCH) ? 1u :
                 ((Seq->ReducedStillPictureHeader != 0u) ? 0u : S->FrameSizeOverride);

  if (Seq->ReducedStillPictureHeader == 0u) {
    Av1WPutBits (&W, S->ShowExisting, 1u);
    if (S->ShowExisting != 0u) {
      Av1WPutBits (&W, S->FrameToShowMapIdx, 3u);
      return (W.BitPos + 7u) / 8u;
    }
    Av1WPutBits (&W, FrameType, 2u);
    Av1WPutBits (&W, ShowFrame, 1u);
    if ((ShowFrame != 0u) && (Seq->DecoderModelInfoPresent != 0u) &&
        (Seq->EqualPictureInterval == 0u)) {
      Av1WPutBits (&W, 0u, Seq->FramePresentationTimeLengthMinus1 + 1u);
    }
    if (ShowFrame == 0u) {
      Av1WPutBits (&W, S->Showable, 1u);
    }
    if ((FrameType == VPA_FRAME_TYPE_SWITCH) ||
        ((FrameType == VPA_FRAME_TYPE_KEY) && (ShowFrame != 0u))) {
      ErrorResilient = 1u;
    } else {
      ErrorResilient = S->ErrorResilient;
      Av1WPutBits (&W, ErrorResilient, 1u);
    }
  } else {
    ErrorResilient = 1u;
  }

  Av1WPutBits (&W, S->DisableCdfUpdate, 1u);
  if (Seq->SeqForceScreenContentTools == VPA_SELECT_SCREEN_TOOLS) {
    AllowScreen = S->AllowScreenContentTools;
    Av1WPutBits (&W, AllowScreen, 1u);
  } else {
    AllowScreen = Seq->SeqForceScreenContentTools;
  }
  if (AllowScreen != 0u) {
    if (Seq->SeqForceIntegerMv == VPA_SELECT_INTEGER_MV) {
      ForceInteger = S->ForceIntegerMv;
      Av1WPutBits (&W, ForceInteger, 1u);
    } else {
      ForceInteger = Seq->SeqForceIntegerMv;
    }
  } else {
    ForceInteger = 0u;
  }
  if (FrameIsIntra != 0u) {
    ForceInteger = 1u;
  }
  if (Seq->FrameIdNumbersPresent != 0u) {
    Av1WPutBits (&W, S->CurrentFrameId,
                 Seq->AdditionalFrameIdLength + Seq->DeltaFrameIdLength);
  }
  if ((FrameType != VPA_FRAME_TYPE_SWITCH) &&
      (Seq->ReducedStillPictureHeader == 0u)) {
    Av1WPutBits (&W, S->FrameSizeOverride, 1u);
  }
  Av1WPutBits (&W, S->OrderHint, Seq->OrderHintBits);
  if ((FrameIsIntra != 0u) || (ErrorResilient != 0u)) {
    /* primary_ref_frame = PRIMARY_REF_NONE */
  } else {
    Av1WPutBits (&W, S->PrimaryRefFrame, 3u);
  }
  if (Seq->DecoderModelInfoPresent != 0u) {
    Av1WPutBits (&W, S->BufferRemovalTimePresent, 1u);
    if (S->BufferRemovalTimePresent != 0u) {
      for (I = 0u; I <= Seq->OperatingPointsCntMinus1; I++) {
        if (Seq->DecoderModelPresent[I] != 0u) {
          uint32_t OpPtIdc = Seq->OperatingPointIdc[I];
          uint32_t InTemporalLayer = OpPtIdc & 1u;
          uint32_t InSpatialLayer = (OpPtIdc >> 8u) & 1u;

          if ((OpPtIdc == 0u) ||
              ((InTemporalLayer != 0u) && (InSpatialLayer != 0u))) {
            Av1WPutBits (&W, S->BufferRemovalTime[I],
                         Seq->BufferRemovalTimeLengthMinus1 + 1u);
          }
        }
      }
    }
  }
  if ((FrameType == VPA_FRAME_TYPE_SWITCH) ||
      ((FrameType == VPA_FRAME_TYPE_KEY) && (ShowFrame != 0u))) {
    Refresh = 0xffu;
  } else {
    Refresh = S->RefreshFrameFlags;
    Av1WPutBits (&W, Refresh, 8u);
  }
  if ((FrameIsIntra == 0u) || (Refresh != 0xffu)) {
    if ((ErrorResilient != 0u) && (Seq->EnableOrderHint != 0u)) {
      for (I = 0u; I < VPA_NUM_REF_FRAMES; I++) {
        Av1WPutBits (&W, S->RefOrderHint[I], Seq->OrderHintBits);
      }
    }
  }

  if (FrameIsIntra != 0u) {
    if (SizeOverride != 0u) {
      Av1WPutBits (&W, S->FrameWidth - 1u, Seq->FrameWidthBits);
      Av1WPutBits (&W, S->FrameHeight - 1u, Seq->FrameHeightBits);
    }
    if (Seq->EnableSuperres != 0u) {
      Av1WPutBits (&W, S->UseSuperres, 1u);
    }
    if (S->UseSuperres != 0u) {
      Av1WPutBits (&W, S->CodedDenom, VPA_SUPERRES_DENOM_BITS);
    }
    Av1WPutBits (&W, S->RenderAndFrameSizeDifferent, 1u);
    if (S->RenderAndFrameSizeDifferent != 0u) {
      Av1WPutBits (&W, S->RenderWidth - 1u, 16u);
      Av1WPutBits (&W, S->RenderHeight - 1u, 16u);
    }
    if ((AllowScreen != 0u) && (S->UseSuperres == 0u)) {
      Av1WPutBits (&W, S->AllowIntrabc, 1u);
    }
  } else {
    if (Seq->EnableOrderHint != 0u) {
      Av1WPutBits (&W, S->FrameRefsShortSignaling, 1u);
      if (S->FrameRefsShortSignaling != 0u) {
        Av1WPutBits (&W, S->LastFrameIdx, 3u);
        Av1WPutBits (&W, S->GoldFrameIdx, 3u);
      }
    }
    for (I = 0u; I < VPA_REFS_PER_FRAME; I++) {
      if (S->FrameRefsShortSignaling == 0u) {
        Av1WPutBits (&W, S->RefFrameIdx[I], 3u);
      }
      if (Seq->FrameIdNumbersPresent != 0u) {
        Av1WPutBits (&W, S->DeltaFrameId[I] - 1u, Seq->DeltaFrameIdLength);
      }
    }
    if ((SizeOverride != 0u) && (ErrorResilient == 0u)) {
      if (S->FoundRef != 0u) {
        Av1WPutBits (&W, 1u, 1u);
        if (Seq->EnableSuperres != 0u) {
          Av1WPutBits (&W, S->UseSuperres, 1u);
        }
        if (S->UseSuperres != 0u) {
          Av1WPutBits (&W, S->CodedDenom, VPA_SUPERRES_DENOM_BITS);
        }
      } else {
        for (I = 0u; I < VPA_REFS_PER_FRAME; I++) {
          Av1WPutBits (&W, 0u, 1u);
        }
        Av1WPutBits (&W, S->FrameWidth - 1u, Seq->FrameWidthBits);
        Av1WPutBits (&W, S->FrameHeight - 1u, Seq->FrameHeightBits);
        if (Seq->EnableSuperres != 0u) {
          Av1WPutBits (&W, S->UseSuperres, 1u);
        }
        if (S->UseSuperres != 0u) {
          Av1WPutBits (&W, S->CodedDenom, VPA_SUPERRES_DENOM_BITS);
        }
        Av1WPutBits (&W, S->RenderAndFrameSizeDifferent, 1u);
        if (S->RenderAndFrameSizeDifferent != 0u) {
          Av1WPutBits (&W, S->RenderWidth - 1u, 16u);
          Av1WPutBits (&W, S->RenderHeight - 1u, 16u);
        }
      }
    } else {
      if (SizeOverride != 0u) {
        Av1WPutBits (&W, S->FrameWidth - 1u, Seq->FrameWidthBits);
        Av1WPutBits (&W, S->FrameHeight - 1u, Seq->FrameHeightBits);
      }
      if (Seq->EnableSuperres != 0u) {
        Av1WPutBits (&W, S->UseSuperres, 1u);
      }
      if (S->UseSuperres != 0u) {
        Av1WPutBits (&W, S->CodedDenom, VPA_SUPERRES_DENOM_BITS);
      }
      Av1WPutBits (&W, S->RenderAndFrameSizeDifferent, 1u);
      if (S->RenderAndFrameSizeDifferent != 0u) {
        Av1WPutBits (&W, S->RenderWidth - 1u, 16u);
        Av1WPutBits (&W, S->RenderHeight - 1u, 16u);
      }
    }
    if (ForceInteger == 0u) {
      Av1WPutBits (&W, S->AllowHighPrecisionMv, 1u);
    }
    Av1WPutBits (&W, S->IsFilterSwitchable, 1u);
    if (S->IsFilterSwitchable == 0u) {
      Av1WPutBits (&W, S->InterpolationFilter, 2u);
    }
  }

  Av1WPutBits (&W, 1u, 1u);
  if (W.Overflow != 0) {
    return 0u;
  }
  return (W.BitPos + 7u) / 8u;
}

/* 用位写入器拼出的序列头作帧头的输入：8 位 352×288、带 timing 与 decoder model、
   只帧内帧的简化头三种。 */
void
Av1SeqBase (VPA_SEQ_HEADER *Seq)
{
  uint8_t Buf[256];
  static const AV1_SEQ_SPEC k = { 0u, 8u, 0u, 1u, 0u, 0u, 352u, 288u, 0u };
  size_t N = Av1SeqBuild (Buf, sizeof (Buf), &k);

  (void)VpaSeqHeaderParse (Buf, N, Seq);
}

static void
Av1SeqTiming (VPA_SEQ_HEADER *Seq)
{
  uint8_t Buf[256];
  static const AV1_SEQ_SPEC k = { 0u, 8u, 0u, 0u, 1u, 0u, 352u, 288u, 0u };
  size_t N = Av1SeqBuild (Buf, sizeof (Buf), &k);

  (void)VpaSeqHeaderParse (Buf, N, Seq);
}

static void
Av1SeqReduced (VPA_SEQ_HEADER *Seq)
{
  uint8_t Buf[256];
  static const AV1_SEQ_SPEC k = { 0u, 8u, 0u, 1u, 0u, 1u, 66u, 66u, 0u };
  size_t N = Av1SeqBuild (Buf, sizeof (Buf), &k);

  (void)VpaSeqHeaderParse (Buf, N, Seq);
}

/* 帧头前半：关键帧与帧内帧、帧间帧的显式与短参考、SWITCH、show_existing_frame、
   简化头、帧号、buffer_removal_time、超分、set_frame_refs、截断与两条符合性拒绝。 */
static void
TestAv1FrameHeader (void)
{
  uint8_t Buf[512];
  VPA_SEQ_HEADER Seq;
  VPA_REF_STATE Refs;
  VPA_FRAME_HEADER Fh;
  AV1_FRAME_SPEC S;
  size_t N;
  uint32_t I;
  int Ok = 1;
  int Rc;

  g_why[0] = '\0';

  /* 关键帧，显示，不覆盖尺寸，超分关，渲染尺寸相同，allow_intrabc 读到 1。 */
  {
    Av1SeqBase (&Seq);
    memset (&Refs, 0, sizeof (Refs));
    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_KEY;
    S.ShowFrame = 1u;
    S.AllowScreenContentTools = 1u;
    S.OrderHint = 5u;
    S.AllowIntrabc = 1u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Ok = ExpectU32 ("fh key bytes", (uint32_t)(N > 0u), 1u);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    Ok = Ok && ExpectU32 ("fh key rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("fh key show existing", Fh.ShowExistingFrame, 0u);
    Ok = Ok && ExpectU32 ("fh key type", Fh.FrameType, VPA_FRAME_TYPE_KEY);
    Ok = Ok && ExpectU32 ("fh key intra", Fh.FrameIsIntra, 1u);
    Ok = Ok && ExpectU32 ("fh key show", Fh.ShowFrame, 1u);
    Ok = Ok && ExpectU32 ("fh key showable", Fh.ShowableFrame, 0u);
    Ok = Ok && ExpectU32 ("fh key error resilient", Fh.ErrorResilientMode, 1u);
    Ok = Ok && ExpectU32 ("fh key disable cdf", Fh.DisableCdfUpdate, 0u);
    Ok = Ok && ExpectU32 ("fh key screen", Fh.AllowScreenContentTools, 1u);
    Ok = Ok && ExpectU32 ("fh key integer mv", Fh.ForceIntegerMv, 1u);
    Ok = Ok && ExpectU32 ("fh key override", Fh.FrameSizeOverrideFlag, 0u);
    Ok = Ok && ExpectU32 ("fh key order hint", Fh.OrderHint, 5u);
    Ok = Ok && ExpectU32 ("fh key primary", Fh.PrimaryRefFrame, VPA_PRIMARY_REF_NONE);
    Ok = Ok && ExpectU32 ("fh key refresh", Fh.RefreshFrameFlags, 0xffu);
    Ok = Ok && ExpectU32 ("fh key width", Fh.FrameWidth, 352u);
    Ok = Ok && ExpectU32 ("fh key upscaled", Fh.UpscaledWidth, 352u);
    Ok = Ok && ExpectU32 ("fh key height", Fh.FrameHeight, 288u);
    Ok = Ok && ExpectU32 ("fh key render width", Fh.RenderWidth, 352u);
    Ok = Ok && ExpectU32 ("fh key render height", Fh.RenderHeight, 288u);
    Ok = Ok && ExpectU32 ("fh key mi cols", Fh.MiCols, 88u);
    Ok = Ok && ExpectU32 ("fh key mi rows", Fh.MiRows, 72u);
    Ok = Ok && ExpectU32 ("fh key intrabc", Fh.AllowIntrabc, 1u);
    Ok = Ok && ExpectU32 ("fh key stop", Fh.Stop, VPA_FRAME_STOP_INTRAB);
    Ok = Ok && ExpectU32 ("fh key no error", (uint32_t)(Fh.Err.Field == NULL), 1u);
    Expect ("av1-frame-key", Ok);
  }

  /* 关键帧，覆盖尺寸，超分 352×288 缩到 235，渲染尺寸 360×300，屏幕内容关。 */
  {
    Av1SeqBase (&Seq);
    memset (&Refs, 0, sizeof (Refs));
    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_KEY;
    S.ShowFrame = 1u;
    S.OrderHint = 9u;
    S.FrameSizeOverride = 1u;
    S.FrameWidth = 352u;
    S.FrameHeight = 288u;
    S.UseSuperres = 1u;
    S.CodedDenom = 3u;
    S.RenderAndFrameSizeDifferent = 1u;
    S.RenderWidth = 360u;
    S.RenderHeight = 300u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("fh super rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("fh super upscaled", Fh.UpscaledWidth, 352u);
    Ok = Ok && ExpectU32 ("fh super width", Fh.FrameWidth, 235u);
    Ok = Ok && ExpectU32 ("fh super height", Fh.FrameHeight, 288u);
    Ok = Ok && ExpectU32 ("fh super denom", Fh.SuperresDenom, 12u);
    Ok = Ok && ExpectU32 ("fh super render width", Fh.RenderWidth, 360u);
    Ok = Ok && ExpectU32 ("fh super render height", Fh.RenderHeight, 300u);
    Ok = Ok && ExpectU32 ("fh super mi cols", Fh.MiCols, 60u);
    Ok = Ok && ExpectU32 ("fh super mi rows", Fh.MiRows, 72u);
    Ok = Ok && ExpectU32 ("fh super intrabc", Fh.AllowIntrabc, 0u);
    Ok = Ok && ExpectU32 ("fh super stop", Fh.Stop, VPA_FRAME_STOP_INTRAB);
    Expect ("av1-frame-superres", Ok);
  }

  /* 帧间帧，不显示（读 showable_frame），显式 7 个参考，插值滤波 3。 */
  {
    Av1SeqBase (&Seq);
    memset (&Refs, 0, sizeof (Refs));
    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_INTER;
    S.ShowFrame = 0u;
    S.Showable = 1u;
    S.AllowScreenContentTools = 1u;
    S.OrderHint = 20u;
    S.PrimaryRefFrame = 2u;
    S.RefreshFrameFlags = 0x0fu;
    S.RefFrameIdx[0] = 1u;
    S.RefFrameIdx[1] = 2u;
    S.RefFrameIdx[2] = 3u;
    S.RefFrameIdx[3] = 4u;
    S.RefFrameIdx[4] = 5u;
    S.RefFrameIdx[5] = 6u;
    S.RefFrameIdx[6] = 7u;
    S.AllowHighPrecisionMv = 1u;
    S.InterpolationFilter = 3u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("fh inter rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("fh inter type", Fh.FrameType, VPA_FRAME_TYPE_INTER);
    Ok = Ok && ExpectU32 ("fh inter intra", Fh.FrameIsIntra, 0u);
    Ok = Ok && ExpectU32 ("fh inter show", Fh.ShowFrame, 0u);
    Ok = Ok && ExpectU32 ("fh inter showable", Fh.ShowableFrame, 1u);
    Ok = Ok && ExpectU32 ("fh inter error resilient", Fh.ErrorResilientMode, 0u);
    Ok = Ok && ExpectU32 ("fh inter override", Fh.FrameSizeOverrideFlag, 0u);
    Ok = Ok && ExpectU32 ("fh inter primary", Fh.PrimaryRefFrame, 2u);
    Ok = Ok && ExpectU32 ("fh inter refresh", Fh.RefreshFrameFlags, 0x0fu);
    Ok = Ok && ExpectU32 ("fh inter short", Fh.FrameRefsShortSignaling, 0u);
    Ok = Ok && ExpectU32 ("fh inter ref0", Fh.RefFrameIdx[0], 1u);
    Ok = Ok && ExpectU32 ("fh inter ref6", Fh.RefFrameIdx[6], 7u);
    Ok = Ok && ExpectU32 ("fh inter width", Fh.FrameWidth, 352u);
    Ok = Ok && ExpectU32 ("fh inter render width", Fh.RenderWidth, 352u);
    Ok = Ok && ExpectU32 ("fh inter integer mv", Fh.ForceIntegerMv, 0u);
    Ok = Ok && ExpectU32 ("fh inter hp mv", Fh.AllowHighPrecisionMv, 1u);
    Ok = Ok && ExpectU32 ("fh inter filter", Fh.InterpolationFilter, 3u);
    Ok = Ok && ExpectU32 ("fh inter stop", Fh.Stop, VPA_FRAME_STOP_INTERP);
    Expect ("av1-frame-inter", Ok);
  }

  /* 帧间帧，短参考：set_frame_refs 由 last=1、gold=4 与 8 个 order hint 推出
     {1,3,2,4,5,6,7}；found_ref 命中第 0 个参考，抄它的尺寸；插值滤波可切换。 */
  {
    Av1SeqBase (&Seq);
    memset (&Refs, 0, sizeof (Refs));
    Refs.RefOrderHint[0] = 60u;
    Refs.RefOrderHint[1] = 62u;
    Refs.RefOrderHint[2] = 64u;
    Refs.RefOrderHint[3] = 66u;
    Refs.RefOrderHint[4] = 68u;
    Refs.RefOrderHint[5] = 72u;
    Refs.RefOrderHint[6] = 74u;
    Refs.RefOrderHint[7] = 76u;
    for (I = 0u; I < VPA_NUM_REF_FRAMES; I++) {
      Refs.RefValid[I] = 1u;   /* 八个槽都存过帧：found_ref 只抄有效槽的尺寸（规范 6.8.2） */
    }
    Refs.RefUpscaledWidth[1] = 352u;
    Refs.RefFrameHeight[1] = 288u;
    Refs.RefRenderWidth[1] = 352u;
    Refs.RefRenderHeight[1] = 288u;
    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_INTER;
    S.ShowFrame = 1u;
    S.AllowScreenContentTools = 1u;
    S.ForceIntegerMv = 1u;
    S.OrderHint = 70u;
    S.PrimaryRefFrame = 0u;
    S.RefreshFrameFlags = 0x01u;
    S.FrameRefsShortSignaling = 1u;
    S.LastFrameIdx = 1u;
    S.GoldFrameIdx = 4u;
    S.FrameSizeOverride = 1u;
    S.FoundRef = 1u;
    S.IsFilterSwitchable = 1u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("fh short rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("fh short signaling", Fh.FrameRefsShortSignaling, 1u);
    Ok = Ok && ExpectU32 ("fh short last", Fh.LastFrameIdx, 1u);
    Ok = Ok && ExpectU32 ("fh short gold", Fh.GoldFrameIdx, 4u);
    Ok = Ok && ExpectU32 ("fh short ref0", Fh.RefFrameIdx[0], 1u);
    Ok = Ok && ExpectU32 ("fh short ref1", Fh.RefFrameIdx[1], 3u);
    Ok = Ok && ExpectU32 ("fh short ref2", Fh.RefFrameIdx[2], 2u);
    Ok = Ok && ExpectU32 ("fh short ref3", Fh.RefFrameIdx[3], 4u);
    Ok = Ok && ExpectU32 ("fh short ref4", Fh.RefFrameIdx[4], 5u);
    Ok = Ok && ExpectU32 ("fh short ref5", Fh.RefFrameIdx[5], 6u);
    Ok = Ok && ExpectU32 ("fh short ref6", Fh.RefFrameIdx[6], 7u);
    Ok = Ok && ExpectU32 ("fh short width", Fh.FrameWidth, 352u);
    Ok = Ok && ExpectU32 ("fh short height", Fh.FrameHeight, 288u);
    Ok = Ok && ExpectU32 ("fh short filter", Fh.InterpolationFilter,
                          VPA_INTERP_SWITCHABLE);
    Ok = Ok && ExpectU32 ("fh short hp mv", Fh.AllowHighPrecisionMv, 0u);
    Ok = Ok && ExpectU32 ("fh short stop", Fh.Stop, VPA_FRAME_STOP_INTERP);
    Expect ("av1-frame-short-refs", Ok);

    /* 同一个帧头，命中的参考槽 1 是空槽（RefValid 为 0）：规范 6.8.2 要求 ref_frame_idx 指到
       有效槽，按符合性拒绝，字段 ref_frame_idx、取值 1。空槽的尺寸是 0，照抄时后面的 tile
       信息会按 0 个超级块去算（多层码流的第一遍走读曾这样除以 0）。 */
    Refs.RefValid[1] = 0u;
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("fh found_ref empty slot rc", (uint32_t)Rc, (uint32_t)VPA_ERR_CONFORM);
    Ok = Ok && ExpectU32 ("fh found_ref empty slot field",
                          (uint32_t)((Fh.Err.Field != NULL) && (strcmp (Fh.Err.Field, "ref_frame_idx") == 0)), 1u);
    Ok = Ok && ExpectU32 ("fh found_ref empty slot value", Fh.Err.Value, 1u);
    Expect ("av1-frame-found-ref-empty-slot", Ok);
  }

  /* 帧间帧，短参考但 found_ref 全 0：退回 frame_size 与 render_size。 */
  {
    Av1SeqBase (&Seq);
    memset (&Refs, 0, sizeof (Refs));
    Refs.RefOrderHint[0] = 60u;
    Refs.RefOrderHint[1] = 62u;
    Refs.RefOrderHint[2] = 64u;
    Refs.RefOrderHint[3] = 66u;
    Refs.RefOrderHint[4] = 68u;
    Refs.RefOrderHint[5] = 72u;
    Refs.RefOrderHint[6] = 74u;
    Refs.RefOrderHint[7] = 76u;
    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_INTER;
    S.ShowFrame = 1u;
    S.AllowScreenContentTools = 1u;
    S.ForceIntegerMv = 1u;
    S.OrderHint = 70u;
    S.RefreshFrameFlags = 0x01u;
    S.FrameRefsShortSignaling = 1u;
    S.LastFrameIdx = 1u;
    S.GoldFrameIdx = 4u;
    S.FrameSizeOverride = 1u;
    S.FrameWidth = 352u;
    S.FrameHeight = 288u;
    S.InterpolationFilter = 1u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("fh found0 rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("fh found0 width", Fh.FrameWidth, 352u);
    Ok = Ok && ExpectU32 ("fh found0 height", Fh.FrameHeight, 288u);
    Ok = Ok && ExpectU32 ("fh found0 render width", Fh.RenderWidth, 352u);
    Ok = Ok && ExpectU32 ("fh found0 filter", Fh.InterpolationFilter, 1u);
    Ok = Ok && ExpectU32 ("fh found0 stop", Fh.Stop, VPA_FRAME_STOP_INTERP);
    Expect ("av1-frame-found-ref0", Ok);
  }

  /* SWITCH 帧：错误恢复与覆盖标志由帧类型定，刷新全部参考。 */
  {
    Av1SeqBase (&Seq);
    memset (&Refs, 0, sizeof (Refs));
    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_SWITCH;
    S.ShowFrame = 1u;
    S.AllowScreenContentTools = 1u;
    S.ForceIntegerMv = 1u;
    S.OrderHint = 30u;
    S.FrameWidth = 352u;
    S.FrameHeight = 288u;
    S.InterpolationFilter = 1u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("fh switch rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("fh switch type", Fh.FrameType, VPA_FRAME_TYPE_SWITCH);
    Ok = Ok && ExpectU32 ("fh switch intra", Fh.FrameIsIntra, 0u);
    Ok = Ok && ExpectU32 ("fh switch error resilient", Fh.ErrorResilientMode, 1u);
    Ok = Ok && ExpectU32 ("fh switch override", Fh.FrameSizeOverrideFlag, 1u);
    Ok = Ok && ExpectU32 ("fh switch primary", Fh.PrimaryRefFrame, VPA_PRIMARY_REF_NONE);
    Ok = Ok && ExpectU32 ("fh switch refresh", Fh.RefreshFrameFlags, 0xffu);
    Ok = Ok && ExpectU32 ("fh switch width", Fh.FrameWidth, 352u);
    Ok = Ok && ExpectU32 ("fh switch filter", Fh.InterpolationFilter, 1u);
    Ok = Ok && ExpectU32 ("fh switch stop", Fh.Stop, VPA_FRAME_STOP_INTERP);
    Expect ("av1-frame-switch", Ok);
  }

  /* INTRA_ONLY 帧：错误恢复置 1、刷新不是全部，逐帧读 8 个 ref_order_hint。 */
  {
    Av1SeqBase (&Seq);
    memset (&Refs, 0, sizeof (Refs));
    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_INTRA_ONLY;
    S.ShowFrame = 1u;
    S.ErrorResilient = 1u;
    S.AllowScreenContentTools = 1u;
    S.OrderHint = 40u;
    S.RefreshFrameFlags = 0x0fu;
    S.RefOrderHint[0] = 1u;
    S.RefOrderHint[7] = 8u;
    S.AllowIntrabc = 1u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("fh intra-only rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("fh intra-only type", Fh.FrameType,
                          VPA_FRAME_TYPE_INTRA_ONLY);
    Ok = Ok && ExpectU32 ("fh intra-only intra", Fh.FrameIsIntra, 1u);
    Ok = Ok && ExpectU32 ("fh intra-only error resilient", Fh.ErrorResilientMode, 1u);
    Ok = Ok && ExpectU32 ("fh intra-only refresh", Fh.RefreshFrameFlags, 0x0fu);
    Ok = Ok && ExpectU32 ("fh intra-only ref hint0", Fh.RefOrderHint[0], 1u);
    Ok = Ok && ExpectU32 ("fh intra-only ref hint7", Fh.RefOrderHint[7], 8u);
    Ok = Ok && ExpectU32 ("fh intra-only primary", Fh.PrimaryRefFrame,
                          VPA_PRIMARY_REF_NONE);
    Ok = Ok && ExpectU32 ("fh intra-only intrabc", Fh.AllowIntrabc, 1u);
    Ok = Ok && ExpectU32 ("fh intra-only stop", Fh.Stop, VPA_FRAME_STOP_INTRAB);
    Expect ("av1-frame-intra-only", Ok);
  }

  /* show_existing_frame：读到 frame_to_show_map_idx 为止。 */
  {
    Av1SeqBase (&Seq);
    memset (&Refs, 0, sizeof (Refs));
    memset (&S, 0, sizeof (S));
    S.ShowExisting = 1u;
    S.FrameToShowMapIdx = 3u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("fh existing rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("fh existing flag", Fh.ShowExistingFrame, 1u);
    Ok = Ok && ExpectU32 ("fh existing map", Fh.FrameToShowMapIdx, 3u);
    Ok = Ok && ExpectU32 ("fh existing stop", Fh.Stop, VPA_FRAME_STOP_EXISTING);
    Expect ("av1-frame-existing", Ok);
  }

  /* 简化头：帧类型、显示与错误恢复都由头本身定，order hint 为 0 位。 */
  {
    Av1SeqReduced (&Seq);
    memset (&Refs, 0, sizeof (Refs));
    memset (&S, 0, sizeof (S));
    S.AllowScreenContentTools = 1u;
    S.AllowIntrabc = 1u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("fh reduced rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("fh reduced type", Fh.FrameType, VPA_FRAME_TYPE_KEY);
    Ok = Ok && ExpectU32 ("fh reduced intra", Fh.FrameIsIntra, 1u);
    Ok = Ok && ExpectU32 ("fh reduced show", Fh.ShowFrame, 1u);
    Ok = Ok && ExpectU32 ("fh reduced showable", Fh.ShowableFrame, 0u);
    Ok = Ok && ExpectU32 ("fh reduced error resilient", Fh.ErrorResilientMode, 1u);
    Ok = Ok && ExpectU32 ("fh reduced override", Fh.FrameSizeOverrideFlag, 0u);
    Ok = Ok && ExpectU32 ("fh reduced order hint", Fh.OrderHint, 0u);
    Ok = Ok && ExpectU32 ("fh reduced refresh", Fh.RefreshFrameFlags, 0xffu);
    Ok = Ok && ExpectU32 ("fh reduced width", Fh.FrameWidth, 66u);
    Ok = Ok && ExpectU32 ("fh reduced height", Fh.FrameHeight, 66u);
    Ok = Ok && ExpectU32 ("fh reduced mi cols", Fh.MiCols, 18u);
    Ok = Ok && ExpectU32 ("fh reduced intrabc", Fh.AllowIntrabc, 1u);
    Ok = Ok && ExpectU32 ("fh reduced stop", Fh.Stop, VPA_FRAME_STOP_INTRAB);
    Expect ("av1-frame-reduced", Ok);
  }

  /* 带 decoder model 的序列头：buffer_removal_time 只给有解码器模型的操作点读。 */
  {
    Av1SeqTiming (&Seq);
    memset (&Refs, 0, sizeof (Refs));
    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_KEY;
    S.ShowFrame = 1u;
    S.AllowScreenContentTools = 1u;
    S.ForceIntegerMv = 1u;
    S.OrderHint = 7u;
    S.BufferRemovalTimePresent = 1u;
    S.BufferRemovalTime[0] = 0x1abu;
    S.BufferRemovalTime[1] = 0x3cdu;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("fh brt rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("fh brt present", Fh.BufferRemovalTimePresent, 1u);
    Ok = Ok && ExpectU32 ("fh brt op0", Fh.BufferRemovalTime[0], 0x1abu);
    Ok = Ok && ExpectU32 ("fh brt op1", Fh.BufferRemovalTime[1], 0u);
    Ok = Ok && ExpectU32 ("fh brt stop", Fh.Stop, VPA_FRAME_STOP_INTRAB);
    Expect ("av1-frame-buffer-removal", Ok);
  }

  /* 帧号：current_frame_id 与 7 个 delta_frame_id 推出 expectedFrameId。 */
  {
    Av1SeqBase (&Seq);
    Seq.FrameIdNumbersPresent = 1u;
    Seq.DeltaFrameIdLength = 4u;
    Seq.AdditionalFrameIdLength = 3u;
    memset (&Refs, 0, sizeof (Refs));
    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_INTER;
    S.ShowFrame = 1u;
    S.AllowScreenContentTools = 1u;
    S.ForceIntegerMv = 1u;
    S.OrderHint = 20u;
    S.CurrentFrameId = 100u;
    S.RefreshFrameFlags = 0x01u;
    S.RefFrameIdx[0] = 1u;
    S.RefFrameIdx[1] = 2u;
    S.RefFrameIdx[2] = 3u;
    S.RefFrameIdx[3] = 4u;
    S.RefFrameIdx[4] = 5u;
    S.RefFrameIdx[5] = 6u;
    S.RefFrameIdx[6] = 7u;
    S.DeltaFrameId[0] = 1u;
    S.DeltaFrameId[1] = 2u;
    S.DeltaFrameId[2] = 3u;
    S.DeltaFrameId[3] = 4u;
    S.DeltaFrameId[4] = 5u;
    S.DeltaFrameId[5] = 6u;
    S.DeltaFrameId[6] = 7u;
    S.InterpolationFilter = 1u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("fh ids rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("fh ids current", Fh.CurrentFrameId, 100u);
    Ok = Ok && ExpectU32 ("fh ids delta0", Fh.DeltaFrameId[0], 1u);
    Ok = Ok && ExpectU32 ("fh ids delta6", Fh.DeltaFrameId[6], 7u);
    Ok = Ok && ExpectU32 ("fh ids expected0", Fh.ExpectedFrameId[0], 99u);
    Ok = Ok && ExpectU32 ("fh ids expected6", Fh.ExpectedFrameId[6], 93u);
    Ok = Ok && ExpectU32 ("fh ids stop", Fh.Stop, VPA_FRAME_STOP_INTERP);
    Expect ("av1-frame-ids", Ok);
  }

  /* 截断：关键帧只给 2 个字节时停在 render_and_frame_size_different。 */
  {
    Av1SeqBase (&Seq);
    memset (&Refs, 0, sizeof (Refs));
    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_KEY;
    S.ShowFrame = 1u;
    S.AllowScreenContentTools = 1u;
    S.OrderHint = 5u;
    S.AllowIntrabc = 1u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Ok = ExpectU32 ("fh trunc full bytes", (uint32_t)(N > 2u), 1u);
    Rc = VpaFrameHeaderParse (Buf, 2u, &Seq, &Refs, &Fh);
    Ok = Ok && ExpectU32 ("fh trunc rc", (uint32_t)Rc, (uint32_t)VPA_ERR_TRUNC);
    Ok = Ok && ExpectAv1Str ("fh trunc field", Fh.Err.Field,
                             "render_and_frame_size_different");
    Ok = Ok && ExpectU32 ("fh trunc pos", (uint32_t)Fh.Err.Pos, 16u);
    Expect ("av1-frame-trunc", Ok);
  }

  /* 截断：关键帧覆盖尺寸，缓冲只给 3 个字节时停在 frame_width_minus_1 中间。
     每读一个字段就查 R.Err，Field 不会被下一项覆盖。 */
  {
    Av1SeqBase (&Seq);
    memset (&Refs, 0, sizeof (Refs));
    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_KEY;
    S.ShowFrame = 1u;
    S.AllowScreenContentTools = 1u;
    S.OrderHint = 5u;
    S.FrameSizeOverride = 1u;
    S.FrameWidth = 352u;
    S.FrameHeight = 288u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Ok = ExpectU32 ("fh width trunc full bytes", (uint32_t)(N > 3u), 1u);
    Rc = VpaFrameHeaderParse (Buf, 3u, &Seq, &Refs, &Fh);
    Ok = Ok && ExpectU32 ("fh width trunc rc", (uint32_t)Rc, (uint32_t)VPA_ERR_TRUNC);
    Ok = Ok && ExpectAv1Str ("fh width trunc field", Fh.Err.Field, "frame_width_minus_1");
    Ok = Ok && ExpectU32 ("fh width trunc pos", (uint32_t)Fh.Err.Pos, 15u);
    Expect ("av1-frame-width-trunc", Ok);
  }

  /* 符合性：idLen 超过 16 位时在读 current_frame_id 之前拒绝。 */
  {
    Av1SeqBase (&Seq);
    Seq.FrameIdNumbersPresent = 1u;
    Seq.DeltaFrameIdLength = 17u;
    Seq.AdditionalFrameIdLength = 8u;
    memset (&Refs, 0, sizeof (Refs));
    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_KEY;
    S.ShowFrame = 1u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("fh idlen rc", (uint32_t)Rc, (uint32_t)VPA_ERR_CONFORM);
    Ok = Ok && ExpectAv1Str ("fh idlen field", Fh.Err.Field, "idLen");
    Ok = Ok && ExpectU32 ("fh idlen value", Fh.Err.Value, 25u);
    Ok = Ok && ExpectU32 ("fh idlen pos", (uint32_t)Fh.Err.Pos, 0u);
    Expect ("av1-frame-idlen", Ok);
  }

  /* 符合性：last_frame_idx 的 order hint 不小于当前帧时拒绝。 */
  {
    Av1SeqBase (&Seq);
    memset (&Refs, 0, sizeof (Refs));
    Refs.RefOrderHint[4] = 68u;
    Refs.RefOrderHint[5] = 72u;
    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_INTER;
    S.ShowFrame = 1u;
    S.AllowScreenContentTools = 1u;
    S.ForceIntegerMv = 1u;
    S.OrderHint = 70u;
    S.RefreshFrameFlags = 0x01u;
    S.FrameRefsShortSignaling = 1u;
    S.LastFrameIdx = 5u;
    S.GoldFrameIdx = 4u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("fh order rc", (uint32_t)Rc, (uint32_t)VPA_ERR_CONFORM);
    Ok = Ok && ExpectAv1Str ("fh order field", Fh.Err.Field, "lastOrderHint");
    Ok = Ok && ExpectU32 ("fh order value", Fh.Err.Value, 66u);
    Ok = Ok && ExpectU32 ("fh order pos", (uint32_t)Fh.Err.Pos, 34u);
    Expect ("av1-frame-order-hint", Ok);
  }
}

/* ---- AV1 帧头后半与 tile 组（vdecprobe_av1.h） ------------------------------------------------ */

/* 从 BitPos 起继续写：清掉这一位之后的旧内容，前面已写好的位保留。 */
void
Av1WInitAt (AV1_WRITER *W, uint8_t *Data, size_t Cap, size_t BitPos)
{
  size_t Byte = BitPos >> 3;

  if (Byte < Cap) {
    Data[Byte] &= (uint8_t)(0xffu << (8u - (BitPos & 7u)));
    if ((Byte + 1u) < Cap) {
      memset (Data + Byte + 1u, 0, Cap - Byte - 1u);
    }
  }
  W->Data     = Data;
  W->Cap      = Cap;
  W->BitPos   = BitPos;
  W->Overflow = 0;
}

/* ns(n) 的写法：n 个取值的非对称编码。 */
static void
Av1WPutNs (AV1_WRITER *W, uint32_t Value, uint32_t N)
{
  uint32_t Bits = 0u;
  uint32_t M;

  while ((N >> Bits) != 0u) {
    Bits++;
  }
  M = (1u << Bits) - N;
  if (Value < M) {
    Av1WPutBits (W, Value, Bits - 1u);
  } else {
    Av1WPutBits (W, (Value + M) >> 1, Bits - 1u);
    Av1WPutBits (W, (Value + M) & 1u, 1u);
  }
}

/* read_delta_q 的写法。 */
static void
Av1WPutDeltaQ (AV1_WRITER *W, int32_t Value)
{
  if (Value == 0) {
    Av1WPutBits (W, 0u, 1u);
  } else {
    Av1WPutBits (W, 1u, 1u);
    Av1WPutBits (W, (uint32_t)Value & 0x7fu, 7u);
  }
}

/* inverse_recenter 的反函数：给定参照 R 与结果 X，求写进码流的 v。 */
static uint32_t
Av1InverseRecenterValue (int32_t R, int32_t X)
{
  if (X > (2 * R)) {
    return (uint32_t)X;
  }
  if (X < R) {
    return (uint32_t)(2 * (R - X) - 1);
  }
  return (uint32_t)(2 * (X - R));
}

/* decode_subexp 的反函数：把值 Value 写成 numSyms 个取值里的编码。 */
static void
Av1WPutSubexp (AV1_WRITER *W, uint32_t NumSyms, uint32_t Value)
{
  uint32_t I = 0u;
  uint32_t Mk = 0u;
  uint32_t K = 3u;

  for (;;) {
    uint32_t B2 = (I != 0u) ? (K + I - 1u) : K;
    uint32_t A = 1u << B2;

    if (NumSyms <= (Mk + 3u * A)) {
      Av1WPutNs (W, Value - Mk, NumSyms - Mk);
      return;
    }
    if (Value < (Mk + A)) {
      Av1WPutBits (W, 0u, 1u);
      Av1WPutBits (W, Value - Mk, B2);
      return;
    }
    Av1WPutBits (W, 1u, 1u);
    I++;
    Mk += A;
  }
}

/* read_global_param 的写法：按模型与分量取范围，以 Prev 为参照反算位。 */
static void
Av1WPutGmParam (AV1_WRITER *W, const VPA_FRAME_HEADER *Fh, uint32_t Type, uint32_t Idx,
                const int32_t Prev[6], int32_t Param)
{
  uint32_t AbsBits = VPA_GM_ABS_ALPHA_BITS;
  uint32_t PrecBits = VPA_GM_ALPHA_PREC_BITS;
  uint32_t PrecDiff;
  int32_t Round;
  int32_t Sub;
  int32_t Mx;
  int32_t Low;
  int32_t NumSyms;
  int32_t R0;
  int32_t RU;
  int32_t X;
  int32_t XU;
  uint32_t V;

  if (Idx < 2u) {
    if (Type == VPA_GM_TRANSLATION) {
      AbsBits = VPA_GM_ABS_TRANS_ONLY_BITS -
                ((Fh->AllowHighPrecisionMv != 0u) ? 0u : 1u);
      PrecBits = VPA_GM_TRANS_ONLY_PREC_BITS -
                 ((Fh->AllowHighPrecisionMv != 0u) ? 0u : 1u);
    } else {
      AbsBits = VPA_GM_ABS_TRANS_BITS;
      PrecBits = VPA_GM_TRANS_PREC_BITS;
    }
  }
  PrecDiff = VPA_WARPEDMODEL_PREC_BITS - PrecBits;
  Round = ((Idx % 3u) == 2u) ? (int32_t)(1u << VPA_WARPEDMODEL_PREC_BITS) : 0;
  Sub = ((Idx % 3u) == 2u) ? (int32_t)(1u << PrecBits) : 0;
  Mx = (int32_t)(1u << AbsBits);
  Low = -Mx;
  NumSyms = 2 * Mx + 1;
  R0 = (Prev[Idx] >> PrecDiff) - Sub;
  RU = R0 - Low;
  X = (Param - Round) / (int32_t)(1u << PrecDiff);
  XU = X - Low;
  if ((2 * RU) <= NumSyms) {
    V = Av1InverseRecenterValue (RU, XU);
  } else {
    V = Av1InverseRecenterValue (NumSyms - 1 - RU, NumSyms - 1 - XU);
  }
  Av1WPutSubexp (W, (uint32_t)NumSyms, V);
}

/* tile_info 的写法。均匀间距时按 log2 逐位写增量；非均匀时逐列、逐行写 ns。 */
static void
Av1WPutTileInfo (AV1_WRITER *W, const VPA_SEQ_HEADER *Seq,
                 const VPA_FRAME_HEADER *Fh, const AV1_TAIL *T)
{
  uint32_t SbShift = (Seq->Use128x128Superblock != 0u) ? 5u : 4u;
  uint32_t SbSize = SbShift + 2u;
  uint32_t SbCols = (Seq->Use128x128Superblock != 0u) ? ((Fh->MiCols + 31u) >> 5)
                                                      : ((Fh->MiCols + 15u) >> 4);
  uint32_t SbRows = (Seq->Use128x128Superblock != 0u) ? ((Fh->MiRows + 31u) >> 5)
                                                      : ((Fh->MiRows + 15u) >> 4);
  uint32_t MaxTileWidthSb = VPA_MAX_TILE_WIDTH >> SbSize;
  uint32_t MaxTileAreaSb = VPA_MAX_TILE_AREA >> (2u * SbSize);
  uint32_t MinLog2TileCols = VpaTileLog2 (MaxTileWidthSb, SbCols);
  uint32_t MaxLog2TileCols = VpaTileLog2 (1u, VpaMinU32 (SbCols, VPA_MAX_TILE_COLS));
  uint32_t MaxLog2TileRows = VpaTileLog2 (1u, VpaMinU32 (SbRows, VPA_MAX_TILE_ROWS));
  uint32_t MinLog2Tiles = VpaMaxU32 (MinLog2TileCols,
                                     VpaTileLog2 (MaxTileAreaSb, SbRows * SbCols));
  uint32_t I;
  uint32_t StartSb;
  uint32_t ColsLog2;
  uint32_t RowsLog2;

  Av1WPutBits (W, T->UniformTileSpacing, 1u);
  if (T->UniformTileSpacing != 0u) {
    uint32_t Log2;
    uint32_t MinLog2TileRows;

    for (Log2 = MinLog2TileCols; Log2 < T->TileColsLog2; Log2++) {
      Av1WPutBits (W, 1u, 1u);
    }
    if (T->TileColsLog2 < MaxLog2TileCols) {
      Av1WPutBits (W, 0u, 1u);
    }
    MinLog2TileRows = (MinLog2Tiles > T->TileColsLog2)
                          ? (MinLog2Tiles - T->TileColsLog2) : 0u;
    for (Log2 = MinLog2TileRows; Log2 < T->TileRowsLog2; Log2++) {
      Av1WPutBits (W, 1u, 1u);
    }
    if (T->TileRowsLog2 < MaxLog2TileRows) {
      Av1WPutBits (W, 0u, 1u);
    }
    ColsLog2 = T->TileColsLog2;
    RowsLog2 = T->TileRowsLog2;
  } else {
    uint32_t WidestTileSb = 0u;
    uint32_t Cols = 0u;
    uint32_t Rows = 0u;

    StartSb = 0u;
    for (I = 0u; StartSb < SbCols; I++) {
      uint32_t MaxWidth = VpaMinU32 (SbCols - StartSb, MaxTileWidthSb);

      Av1WPutNs (W, T->WidthInSbsMinus1[I], MaxWidth);
      StartSb += T->WidthInSbsMinus1[I] + 1u;
      WidestTileSb = VpaMaxU32 (WidestTileSb, T->WidthInSbsMinus1[I] + 1u);
      Cols++;
    }
    if (MinLog2Tiles > 0u) {
      MaxTileAreaSb = (SbRows * SbCols) >> (MinLog2Tiles + 1u);
    } else {
      MaxTileAreaSb = SbRows * SbCols;
    }
    StartSb = 0u;
    for (I = 0u; StartSb < SbRows; I++) {
      uint32_t MaxHeight = VpaMinU32 (SbRows - StartSb,
                                      VpaMaxU32 (MaxTileAreaSb / WidestTileSb, 1u));

      Av1WPutNs (W, T->HeightInSbsMinus1[I], MaxHeight);
      StartSb += T->HeightInSbsMinus1[I] + 1u;
      Rows++;
    }
    ColsLog2 = VpaTileLog2 (1u, Cols);
    RowsLog2 = VpaTileLog2 (1u, Rows);
  }
  if ((ColsLog2 > 0u) || (RowsLog2 > 0u)) {
    Av1WPutBits (W, T->ContextUpdateTileId, ColsLog2 + RowsLog2);
    Av1WPutBits (W, T->TileSizeBytesMinus1, 2u);
  }
}

/* 帧头后半的写法。E 用来算 CodedLossless 与 skip mode，与解析一侧的条件一致。 */
static void
Av1TailBuild (AV1_WRITER *W, const VPA_SEQ_HEADER *Seq, const VPA_FRAME_HEADER *Fh,
              const VPA_REF_STATE *Refs, const AV1_TAIL *T)
{
  static const uint32_t k_bits[VPA_SEG_LVL_MAX] = { 8u, 6u, 6u, 6u, 6u, 3u, 0u, 0u };
  static const uint32_t k_signed[VPA_SEG_LVL_MAX] = { 1u, 1u, 1u, 1u, 1u, 0u, 0u, 0u };
  VPA_FRAME_HEADER E;
  uint32_t NumPlanes = (Seq->MonoChrome != 0u) ? 1u : 3u;
  const VPA_SEGMENTATION *SavedSeg = NULL;
  uint32_t I;
  uint32_t J;

  memset (&E, 0, sizeof (E));
  E.FrameIsIntra = Fh->FrameIsIntra;
  E.ErrorResilientMode = Fh->ErrorResilientMode;
  E.PrimaryRefFrame = Fh->PrimaryRefFrame;
  memcpy (E.RefFrameIdx, Fh->RefFrameIdx, sizeof (E.RefFrameIdx));
  E.OrderHint = Fh->OrderHint;
  E.AllowIntrabc = Fh->AllowIntrabc;
  E.FrameWidth = Fh->FrameWidth;
  E.UpscaledWidth = Fh->UpscaledWidth;
  E.ReferenceSelect = T->ReferenceSelect;
  E.Quant.BaseQIdx = T->BaseQIdx;
  E.Quant.DeltaQYDc = T->DeltaQYDc;
  E.Quant.DeltaQUDc = T->DeltaQUDc;
  E.Quant.DeltaQUAc = T->DeltaQUAc;
  if (T->DiffUvDelta != 0u) {
    E.Quant.DeltaQVDc = T->DeltaQVDc;
    E.Quant.DeltaQVAc = T->DeltaQVAc;
  } else {
    E.Quant.DeltaQVDc = T->DeltaQUDc;
    E.Quant.DeltaQVAc = T->DeltaQUAc;
  }
  E.Segmentation.Enabled = T->SegEnabled;
  if (Fh->PrimaryRefFrame != VPA_PRIMARY_REF_NONE) {
    SavedSeg = &Refs->SavedSegmentation[Fh->RefFrameIdx[Fh->PrimaryRefFrame]];
  }
  if (T->SegEnabled != 0u) {
    if (Fh->PrimaryRefFrame == VPA_PRIMARY_REF_NONE) {
      E.Segmentation.UpdateMap = 1u;
      E.Segmentation.UpdateData = 1u;
    } else {
      E.Segmentation.UpdateMap = T->SegUpdateMap;
      E.Segmentation.TemporalUpdate = T->SegTemporalUpdate;
      E.Segmentation.UpdateData = T->SegUpdateData;
    }
    for (I = 0u; I < VPA_MAX_SEGMENTS; I++) {
      for (J = 0u; J < VPA_SEG_LVL_MAX; J++) {
        if (E.Segmentation.UpdateData != 0u) {
          E.Segmentation.FeatureEnabled[I][J] = T->SegFeatureEnabled[I][J];
          E.Segmentation.FeatureData[I][J] = T->SegFeatureData[I][J];
        } else if (SavedSeg != NULL) {
          E.Segmentation.FeatureEnabled[I][J] = SavedSeg->FeatureEnabled[I][J];
          E.Segmentation.FeatureData[I][J] = SavedSeg->FeatureData[I][J];
        }
      }
    }
  }
  VpaComputeLossless (&E);

  if (Fh->FrameIsIntra == 0u) {
    Av1WPutBits (W, T->IsMotionModeSwitchable, 1u);
    if ((Fh->ErrorResilientMode == 0u) && (Seq->EnableRefFrameMvs != 0u)) {
      Av1WPutBits (W, T->UseRefFrameMvs, 1u);
    }
  }
  if ((Seq->ReducedStillPictureHeader == 0u) && (Fh->DisableCdfUpdate == 0u)) {
    Av1WPutBits (W, T->DisableFrameEndUpdateCdf, 1u);
  }
  Av1WPutTileInfo (W, Seq, Fh, T);
  Av1WPutBits (W, T->BaseQIdx, 8u);
  Av1WPutDeltaQ (W, T->DeltaQYDc);
  if (NumPlanes > 1u) {
    if (Seq->SeparateUvDeltaQ != 0u) {
      Av1WPutBits (W, T->DiffUvDelta, 1u);
    }
    Av1WPutDeltaQ (W, T->DeltaQUDc);
    Av1WPutDeltaQ (W, T->DeltaQUAc);
    if (T->DiffUvDelta != 0u) {
      Av1WPutDeltaQ (W, T->DeltaQVDc);
      Av1WPutDeltaQ (W, T->DeltaQVAc);
    }
  }
  Av1WPutBits (W, T->UsingQmatrix, 1u);
  if (T->UsingQmatrix != 0u) {
    Av1WPutBits (W, T->QmY, 4u);
    Av1WPutBits (W, T->QmU, 4u);
    if (Seq->SeparateUvDeltaQ != 0u) {
      Av1WPutBits (W, T->QmV, 4u);
    }
  }
  Av1WPutBits (W, T->SegEnabled, 1u);
  if (T->SegEnabled != 0u) {
    if (Fh->PrimaryRefFrame != VPA_PRIMARY_REF_NONE) {
      Av1WPutBits (W, T->SegUpdateMap, 1u);
      if (T->SegUpdateMap != 0u) {
        Av1WPutBits (W, T->SegTemporalUpdate, 1u);
      }
      Av1WPutBits (W, T->SegUpdateData, 1u);
    }
    if (E.Segmentation.UpdateData != 0u) {
      for (I = 0u; I < VPA_MAX_SEGMENTS; I++) {
        for (J = 0u; J < VPA_SEG_LVL_MAX; J++) {
          Av1WPutBits (W, T->SegFeatureEnabled[I][J], 1u);
          if (T->SegFeatureEnabled[I][J] != 0u) {
            if (k_signed[J] != 0u) {
              Av1WPutBits (W, (uint32_t)T->SegFeatureData[I][J] &
                              ((1u << (k_bits[J] + 1u)) - 1u), k_bits[J] + 1u);
            } else {
              Av1WPutBits (W, (uint32_t)T->SegFeatureData[I][J], k_bits[J]);
            }
          }
        }
      }
    }
  }
  if (T->BaseQIdx > 0u) {
    Av1WPutBits (W, T->DeltaQPresent, 1u);
  }
  if (T->DeltaQPresent != 0u) {
    Av1WPutBits (W, T->DeltaQRes, 2u);
  }
  if (T->DeltaQPresent != 0u) {
    if (Fh->AllowIntrabc == 0u) {
      Av1WPutBits (W, T->DeltaLfPresent, 1u);
    }
    if (T->DeltaLfPresent != 0u) {
      Av1WPutBits (W, T->DeltaLfRes, 2u);
      Av1WPutBits (W, T->DeltaLfMulti, 1u);
    }
  }
  if ((E.CodedLossless == 0u) && (Fh->AllowIntrabc == 0u)) {
    Av1WPutBits (W, T->LfLevel[0], 6u);
    Av1WPutBits (W, T->LfLevel[1], 6u);
    if ((NumPlanes > 1u) && ((T->LfLevel[0] != 0u) || (T->LfLevel[1] != 0u))) {
      Av1WPutBits (W, T->LfLevel[2], 6u);
      Av1WPutBits (W, T->LfLevel[3], 6u);
    }
    Av1WPutBits (W, T->LfSharpness, 3u);
    Av1WPutBits (W, T->LfDeltaEnabled, 1u);
    if (T->LfDeltaEnabled != 0u) {
      Av1WPutBits (W, T->LfDeltaUpdate, 1u);
      if (T->LfDeltaUpdate != 0u) {
        for (I = 0u; I < VPA_TOTAL_REFS_PER_FRAME; I++) {
          Av1WPutBits (W, T->LfUpdateRef[I], 1u);
          if (T->LfUpdateRef[I] != 0u) {
            Av1WPutBits (W, (uint32_t)T->LfRefDelta[I] & 0x7fu, 7u);
          }
        }
        for (I = 0u; I < 2u; I++) {
          Av1WPutBits (W, T->LfUpdateMode[I], 1u);
          if (T->LfUpdateMode[I] != 0u) {
            Av1WPutBits (W, (uint32_t)T->LfModeDelta[I] & 0x7fu, 7u);
          }
        }
      }
    }
  }
  if ((E.CodedLossless == 0u) && (Fh->AllowIntrabc == 0u) &&
      (Seq->EnableCdef != 0u)) {
    Av1WPutBits (W, T->CdefDampingMinus3, 2u);
    Av1WPutBits (W, T->CdefBits, 2u);
    for (I = 0u; I < (1u << T->CdefBits); I++) {
      Av1WPutBits (W, T->CdefYPri[I], 4u);
      Av1WPutBits (W, T->CdefYSec[I], 2u);
      if (NumPlanes > 1u) {
        Av1WPutBits (W, T->CdefUvPri[I], 4u);
        Av1WPutBits (W, T->CdefUvSec[I], 2u);
      }
    }
  }
  if ((E.AllLossless == 0u) && (Fh->AllowIntrabc == 0u) &&
      (Seq->EnableRestoration != 0u)) {
    uint32_t UsesLr = 0u;
    uint32_t UsesChromaLr = 0u;

    for (I = 0u; I < NumPlanes; I++) {
      Av1WPutBits (W, T->LrType[I], 2u);
      if (T->LrType[I] != 0u) {
        UsesLr = 1u;
        if (I > 0u) {
          UsesChromaLr = 1u;
        }
      }
    }
    if (UsesLr != 0u) {
      if (Seq->Use128x128Superblock != 0u) {
        Av1WPutBits (W, T->LrUnitShift - 1u, 1u);
      } else {
        Av1WPutBits (W, (T->LrUnitShift != 0u) ? 1u : 0u, 1u);
        if (T->LrUnitShift != 0u) {
          Av1WPutBits (W, T->LrUnitExtraShift, 1u);
        }
      }
      if ((Seq->SubsamplingX != 0u) && (Seq->SubsamplingY != 0u) &&
          (UsesChromaLr != 0u)) {
        Av1WPutBits (W, T->LrUvShift, 1u);
      }
    }
  }
  if (E.CodedLossless == 0u) {
    Av1WPutBits (W, T->TxModeSelect, 1u);
  }
  if (Fh->FrameIsIntra == 0u) {
    Av1WPutBits (W, T->ReferenceSelect, 1u);
  }
  {
    uint32_t SkipFrame[2];
    uint32_t SkipAllowed = VpaSkipModeFrames (Seq, Refs, &E, SkipFrame);

    if (SkipAllowed != 0u) {
      Av1WPutBits (W, T->SkipModePresent, 1u);
    }
  }
  if ((Fh->FrameIsIntra == 0u) && (Fh->ErrorResilientMode == 0u) &&
      (Seq->EnableWarpedMotion != 0u)) {
    Av1WPutBits (W, T->AllowWarpedMotion, 1u);
  }
  Av1WPutBits (W, T->ReducedTxSet, 1u);
  if (Fh->FrameIsIntra == 0u) {
    for (I = 0u; I < VPA_REFS_PER_FRAME; I++) {
      int32_t Prev[6];
      uint32_t Type;

      if (Fh->PrimaryRefFrame == VPA_PRIMARY_REF_NONE) {
        for (J = 0u; J < 6u; J++) {
          Prev[J] = ((J % 3u) == 2u)
                        ? (int32_t)(1u << VPA_WARPEDMODEL_PREC_BITS) : 0;
        }
      } else {
        uint32_t Slot = Fh->RefFrameIdx[Fh->PrimaryRefFrame];

        for (J = 0u; J < 6u; J++) {
          Prev[J] = Refs->SavedGmParams[Slot][I][J];
        }
      }
      Av1WPutBits (W, T->GmIsGlobal[I], 1u);
      if (T->GmIsGlobal[I] != 0u) {
        Av1WPutBits (W, T->GmIsRotZoom[I], 1u);
        if (T->GmIsRotZoom[I] == 0u) {
          Av1WPutBits (W, T->GmIsTranslation[I], 1u);
        }
        Type = (T->GmIsRotZoom[I] != 0u)
                   ? VPA_GM_ROTZOOM
                   : ((T->GmIsTranslation[I] != 0u) ? VPA_GM_TRANSLATION : VPA_GM_AFFINE);
      } else {
        Type = VPA_GM_IDENTITY;
      }
      if (Type >= VPA_GM_ROTZOOM) {
        Av1WPutGmParam (W, Fh, Type, 2u, Prev, T->GmParam[I][2]);
        Av1WPutGmParam (W, Fh, Type, 3u, Prev, T->GmParam[I][3]);
        if (Type == VPA_GM_AFFINE) {
          Av1WPutGmParam (W, Fh, Type, 4u, Prev, T->GmParam[I][4]);
          Av1WPutGmParam (W, Fh, Type, 5u, Prev, T->GmParam[I][5]);
        }
      }
      if (Type >= VPA_GM_TRANSLATION) {
        Av1WPutGmParam (W, Fh, Type, 0u, Prev, T->GmParam[I][0]);
        Av1WPutGmParam (W, Fh, Type, 1u, Prev, T->GmParam[I][1]);
      }
    }
  }
  if ((Seq->FilmGrainParamsPresent != 0u) &&
      ((Fh->ShowFrame != 0u) || (Fh->ShowableFrame != 0u))) {
    Av1WPutBits (W, T->ApplyGrain, 1u);
    if (T->ApplyGrain != 0u) {
      Av1WPutBits (W, T->GrainSeed, 16u);
      if (Fh->FrameType == VPA_FRAME_TYPE_INTER) {
        Av1WPutBits (W, T->UpdateGrain, 1u);
      }
      if ((Fh->FrameType == VPA_FRAME_TYPE_INTER) && (T->UpdateGrain == 0u)) {
        Av1WPutBits (W, T->GrainRefIdx, 3u);
      } else {
        uint32_t NumPosLuma;
        uint32_t NumPosChroma;

        Av1WPutBits (W, T->NumYPoints, 4u);
        for (I = 0u; I < T->NumYPoints; I++) {
          Av1WPutBits (W, T->PointYValue[I], 8u);
          Av1WPutBits (W, T->PointYScaling[I], 8u);
        }
        if (Seq->MonoChrome == 0u) {
          Av1WPutBits (W, T->ChromaScalingFromLuma, 1u);
        }
        if ((Seq->MonoChrome == 0u) && (T->ChromaScalingFromLuma == 0u) &&
            !((Seq->SubsamplingX != 0u) && (Seq->SubsamplingY != 0u) &&
              (T->NumYPoints == 0u))) {
          Av1WPutBits (W, T->NumCbPoints, 4u);
          for (I = 0u; I < T->NumCbPoints; I++) {
            Av1WPutBits (W, T->PointCbValue[I], 8u);
            Av1WPutBits (W, T->PointCbScaling[I], 8u);
          }
          Av1WPutBits (W, T->NumCrPoints, 4u);
          for (I = 0u; I < T->NumCrPoints; I++) {
            Av1WPutBits (W, T->PointCrValue[I], 8u);
            Av1WPutBits (W, T->PointCrScaling[I], 8u);
          }
        }
        Av1WPutBits (W, T->GrainScalingMinus8, 2u);
        Av1WPutBits (W, T->ArCoeffLag, 2u);
        NumPosLuma = 2u * T->ArCoeffLag * (T->ArCoeffLag + 1u);
        NumPosChroma = (T->NumYPoints != 0u) ? (NumPosLuma + 1u) : NumPosLuma;
        if (T->NumYPoints != 0u) {
          for (I = 0u; I < NumPosLuma; I++) {
            Av1WPutBits (W, T->ArCoeffsYPlus128[I], 8u);
          }
        }
        if ((T->ChromaScalingFromLuma != 0u) || (T->NumCbPoints != 0u)) {
          for (I = 0u; I < NumPosChroma; I++) {
            Av1WPutBits (W, T->ArCoeffsCbPlus128[I], 8u);
          }
        }
        if ((T->ChromaScalingFromLuma != 0u) || (T->NumCrPoints != 0u)) {
          for (I = 0u; I < NumPosChroma; I++) {
            Av1WPutBits (W, T->ArCoeffsCrPlus128[I], 8u);
          }
        }
        Av1WPutBits (W, T->ArCoeffShiftMinus6, 2u);
        Av1WPutBits (W, T->GrainScaleShift, 2u);
        if (T->NumCbPoints != 0u) {
          Av1WPutBits (W, T->CbMult, 8u);
          Av1WPutBits (W, T->CbLumaMult, 8u);
          Av1WPutBits (W, T->CbOffset, 9u);
        }
        if (T->NumCrPoints != 0u) {
          Av1WPutBits (W, T->CrMult, 8u);
          Av1WPutBits (W, T->CrLumaMult, 8u);
          Av1WPutBits (W, T->CrOffset, 9u);
        }
        Av1WPutBits (W, T->OverlapFlag, 1u);
        Av1WPutBits (W, T->ClipToRestrictedRange, 1u);
      }
    }
  }
}

/* 在已解析的前半之后写后半，返回整段非压缩头的字节数。 */
size_t
Av1FrameTailBuild (uint8_t *Buf, size_t Cap, const VPA_SEQ_HEADER *Seq,
                   const VPA_FRAME_HEADER *Fh, const VPA_REF_STATE *Refs,
                   const AV1_TAIL *T)
{
  AV1_WRITER W;

  Av1WInitAt (&W, Buf, Cap, Fh->HeaderBits);
  Av1TailBuild (&W, Seq, Fh, Refs, T);
  Av1WPutBits (&W, 1u, 1u);
  return (W.BitPos + 7u) / 8u;
}

/* 按给定的每个 tile 长度拼一段 tile 组。最后一个 tile 的长度不写（解析时取剩余字节），
   tile 数据用 tile 下标的低 8 位填。 */
size_t
Av1TileGroupBuild (uint8_t *Buf, size_t Cap, const VPA_TILE_INFO *Tile,
                   uint32_t StartEndPresent, uint32_t TgStart, uint32_t TgEnd,
                   const size_t *Sizes)
{
  AV1_WRITER W;
  uint32_t NumTiles = Tile->TileCols * Tile->TileRows;
  uint32_t Count = TgEnd - TgStart + 1u;
  uint32_t I;
  uint32_t J;

  Av1WInit (&W, Buf, Cap);
  if (NumTiles > 1u) {
    Av1WPutBits (&W, StartEndPresent, 1u);
  }
  if (StartEndPresent != 0u) {
    Av1WPutBits (&W, TgStart, Tile->TileColsLog2 + Tile->TileRowsLog2);
    Av1WPutBits (&W, TgEnd, Tile->TileColsLog2 + Tile->TileRowsLog2);
  }
  while ((W.BitPos & 7u) != 0u) {
    Av1WPutBits (&W, 0u, 1u);
  }
  for (I = 0u; I < Count; I++) {
    if ((I + 1u) < Count) {
      for (J = 0u; J < Tile->TileSizeBytes; J++) {
        Av1WPutBits (&W, ((uint32_t)(Sizes[I] - 1u) >> (8u * J)) & 0xffu, 8u);
      }
    }
    for (J = 0u; J < (uint32_t)Sizes[I]; J++) {
      Av1WPutBits (&W, (TgStart + I) & 0xffu, 8u);
    }
  }
  return (W.BitPos + 7u) / 8u;
}


/* 帧头后半：关键帧的无损与完整两档、帧间帧的运动模式与全局运动、参考槽载入、
   颗粒的写入与载入、均匀与非均匀 tile、截断。 */
static void
TestAv1FrameTail (void)
{
  uint8_t Buf[1024];
  VPA_SEQ_HEADER Seq;
  VPA_REF_STATE Refs;
  VPA_FRAME_HEADER Fh;
  AV1_FRAME_SPEC S;
  AV1_TAIL T;
  size_t N;
  int Ok = 1;
  int Rc;
  uint32_t I;

  g_why[0] = '\0';

  /* 关键帧，base_q_idx 为 0：无损，环路滤波、CDEF、LR 与 tx mode 都走短路。 */
  {
    Av1SeqBase (&Seq);
    memset (&Refs, 0, sizeof (Refs));
    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_KEY;
    S.ShowFrame = 1u;
    S.AllowScreenContentTools = 1u;
    S.OrderHint = 5u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("tail key head rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    memset (&T, 0, sizeof (T));
    T.UniformTileSpacing = 1u;
    N = Av1FrameTailBuild (Buf, sizeof (Buf), &Seq, &Fh, &Refs, &T);
    Rc = VpaFrameHeaderParseRest (Buf, N, &Seq, &Refs, &Fh);
    Ok = Ok && ExpectU32 ("tail key rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("tail key stop", Fh.Stop, VPA_FRAME_STOP_END);
    Ok = Ok && ExpectU32 ("tail key tile cols", Fh.Tile.TileCols, 1u);
    Ok = Ok && ExpectU32 ("tail key tile rows", Fh.Tile.TileRows, 1u);
    Ok = Ok && ExpectU32 ("tail key tile size bytes", Fh.Tile.TileSizeBytes, 4u);
    Ok = Ok && ExpectU32 ("tail key coded lossless", Fh.CodedLossless, 1u);
    Ok = Ok && ExpectU32 ("tail key all lossless", Fh.AllLossless, 1u);
    Ok = Ok && ExpectU32 ("tail key lf level", Fh.LoopFilter.Level[0], 0u);
    Ok = Ok && ExpectI32 ("tail key lf intra", Fh.LoopFilter.RefDeltas[VPA_INTRA_FRAME], 1);
    Ok = Ok && ExpectI32 ("tail key lf golden", Fh.LoopFilter.RefDeltas[VPA_GOLDEN_FRAME], -1);
    Ok = Ok && ExpectU32 ("tail key cdef damping", Fh.Cdef.Damping, 3u);
    Ok = Ok && ExpectU32 ("tail key lr", Fh.Lr.FrameRestorationType[0], VPA_RESTORE_NONE);
    Ok = Ok && ExpectU32 ("tail key tx", Fh.TxMode, VPA_TX_MODE_ONLY_4X4);
    Ok = Ok && ExpectU32 ("tail key skip", Fh.SkipModeAllowed, 0u);
    Ok = Ok && ExpectU32 ("tail key gm", Fh.GlobalMotion.GmType[0], VPA_GM_IDENTITY);
    Ok = Ok && ExpectU32 ("tail key grain", Fh.FilmGrain.ApplyGrain, 0u);
    Ok = Ok && ExpectU32 ("tail key end bits", (uint32_t)(Fh.HeaderEndBits > Fh.HeaderBits), 1u);
    Ok = Ok && ExpectU32 ("tail key no error", (uint32_t)(Fh.Err.Field == NULL), 1u);
    Expect ("av1-tail-key-lossless", Ok);

    /* 同一个帧头，前半读完后把 MiCols 置 0（帧宽 0，规范里不会出现）：tile 信息按 0 个超级块
       不能分列，按符合性拒绝、字段 MiCols，不做除法。 */
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    N = Av1FrameTailBuild (Buf, sizeof (Buf), &Seq, &Fh, &Refs, &T);
    Fh.MiCols = 0u;
    Rc = VpaFrameHeaderParseRest (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("tail zero width rc", (uint32_t)Rc, (uint32_t)VPA_ERR_CONFORM);
    Ok = Ok && ExpectU32 ("tail zero width field",
                          (uint32_t)((Fh.Err.Field != NULL) && (strcmp (Fh.Err.Field, "MiCols") == 0)), 1u);
    Expect ("av1-tail-zero-width", Ok);
  }

  /* 关键帧，10 位、separate_uv_delta_q 为 1：量化、分段、delta q 与 delta lf、
     环路滤波的逐项更新、CDEF、LR、tx mode 与 reduced_tx_set 都读到。 */
  {
    static const AV1_SEQ_SPEC k_ten = { 0u, 10u, 0u, 0u, 0u, 0u, 640u, 360u, 0u };
    uint8_t SeqBuf[256];
    size_t SeqN = Av1SeqBuild (SeqBuf, sizeof (SeqBuf), &k_ten);

    (void)VpaSeqHeaderParse (SeqBuf, SeqN, &Seq);
    memset (&Refs, 0, sizeof (Refs));
    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_KEY;
    S.ShowFrame = 1u;
    S.AllowScreenContentTools = 1u;
    S.OrderHint = 9u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("tail full head rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    memset (&T, 0, sizeof (T));
    T.UniformTileSpacing = 1u;
    T.BaseQIdx = 200u;
    T.DeltaQYDc = -2;
    T.DeltaQUDc = 1;
    T.DeltaQUAc = -1;
    T.DiffUvDelta = 1u;
    T.DeltaQVDc = 2;
    T.DeltaQVAc = -3;
    T.UsingQmatrix = 1u;
    T.QmY = 3u;
    T.QmU = 4u;
    T.QmV = 5u;
    T.SegEnabled = 1u;
    T.SegFeatureEnabled[0][VPA_SEG_LVL_ALT_Q] = 1u;
    T.SegFeatureData[0][VPA_SEG_LVL_ALT_Q] = -100;
    T.SegFeatureEnabled[1][VPA_SEG_LVL_ALT_LF_Y_V] = 1u;
    T.SegFeatureData[1][VPA_SEG_LVL_ALT_LF_Y_V] = 5;
    T.SegFeatureEnabled[2][VPA_SEG_LVL_REF_FRAME] = 1u;
    T.SegFeatureData[2][VPA_SEG_LVL_REF_FRAME] = 3;
    T.DeltaQPresent = 1u;
    T.DeltaQRes = 2u;
    T.DeltaLfPresent = 1u;
    T.DeltaLfRes = 1u;
    T.DeltaLfMulti = 1u;
    T.LfLevel[0] = 12u;
    T.LfLevel[1] = 8u;
    T.LfLevel[2] = 6u;
    T.LfLevel[3] = 4u;
    T.LfSharpness = 5u;
    T.LfDeltaEnabled = 1u;
    T.LfDeltaUpdate = 1u;
    T.LfUpdateRef[VPA_INTRA_FRAME] = 1u;
    T.LfRefDelta[VPA_INTRA_FRAME] = 2;
    T.LfUpdateRef[VPA_GOLDEN_FRAME] = 1u;
    T.LfRefDelta[VPA_GOLDEN_FRAME] = -3;
    T.LfUpdateMode[1] = 1u;
    T.LfModeDelta[1] = 4;
    T.CdefDampingMinus3 = 2u;
    T.CdefBits = 2u;
    for (I = 0u; I < 4u; I++) {
      T.CdefYPri[I] = 3u + I;
      T.CdefYSec[I] = I & 3u;
      T.CdefUvPri[I] = 2u + I;
      T.CdefUvSec[I] = (I + 1u) & 3u;
    }
    T.LrType[0] = 2u;
    T.LrType[1] = 1u;
    T.LrType[2] = 3u;
    T.LrUnitShift = 2u;
    T.LrUnitExtraShift = 1u;
    T.LrUvShift = 1u;
    T.TxModeSelect = 1u;
    T.ReducedTxSet = 1u;
    N = Av1FrameTailBuild (Buf, sizeof (Buf), &Seq, &Fh, &Refs, &T);
    Rc = VpaFrameHeaderParseRest (Buf, N, &Seq, &Refs, &Fh);
    Ok = Ok && ExpectU32 ("tail full rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("tail full stop", Fh.Stop, VPA_FRAME_STOP_END);
    Ok = Ok && ExpectU32 ("tail full base q", Fh.Quant.BaseQIdx, 200u);
    Ok = Ok && ExpectI32 ("tail full y dc", Fh.Quant.DeltaQYDc, -2);
    Ok = Ok && ExpectI32 ("tail full u dc", Fh.Quant.DeltaQUDc, 1);
    Ok = Ok && ExpectI32 ("tail full u ac", Fh.Quant.DeltaQUAc, -1);
    Ok = Ok && ExpectI32 ("tail full v dc", Fh.Quant.DeltaQVDc, 2);
    Ok = Ok && ExpectI32 ("tail full v ac", Fh.Quant.DeltaQVAc, -3);
    Ok = Ok && ExpectU32 ("tail full diff uv", Fh.Quant.DiffUvDelta, 1u);
    Ok = Ok && ExpectU32 ("tail full qm y", Fh.Quant.QmY, 3u);
    Ok = Ok && ExpectU32 ("tail full qm v", Fh.Quant.QmV, 5u);
    Ok = Ok && ExpectU32 ("tail full seg enabled", Fh.Segmentation.Enabled, 1u);
    Ok = Ok && ExpectU32 ("tail full seg update data", Fh.Segmentation.UpdateData, 1u);
    Ok = Ok && ExpectI32 ("tail full seg alt q", Fh.Segmentation.FeatureData[0][VPA_SEG_LVL_ALT_Q], -100);
    Ok = Ok && ExpectI32 ("tail full seg lf", Fh.Segmentation.FeatureData[1][VPA_SEG_LVL_ALT_LF_Y_V], 5);
    Ok = Ok && ExpectI32 ("tail full seg ref", Fh.Segmentation.FeatureData[2][VPA_SEG_LVL_REF_FRAME], 3);
    Ok = Ok && ExpectU32 ("tail full last seg", Fh.Segmentation.LastActiveSegId, 2u);
    Ok = Ok && ExpectU32 ("tail full preskip", Fh.Segmentation.SegIdPreSkip, 1u);
    Ok = Ok && ExpectU32 ("tail full delta q", Fh.DeltaQPresent, 1u);
    Ok = Ok && ExpectU32 ("tail full delta q res", Fh.DeltaQRes, 2u);
    Ok = Ok && ExpectU32 ("tail full delta lf", Fh.DeltaLfPresent, 1u);
    Ok = Ok && ExpectU32 ("tail full delta lf res", Fh.DeltaLfRes, 1u);
    Ok = Ok && ExpectU32 ("tail full delta lf multi", Fh.DeltaLfMulti, 1u);
    Ok = Ok && ExpectU32 ("tail full coded lossless", Fh.CodedLossless, 0u);
    Ok = Ok && ExpectU32 ("tail full lf level 0", Fh.LoopFilter.Level[0], 12u);
    Ok = Ok && ExpectU32 ("tail full lf level 3", Fh.LoopFilter.Level[3], 4u);
    Ok = Ok && ExpectU32 ("tail full lf sharpness", Fh.LoopFilter.Sharpness, 5u);
    Ok = Ok && ExpectI32 ("tail full lf intra", Fh.LoopFilter.RefDeltas[VPA_INTRA_FRAME], 2);
    Ok = Ok && ExpectI32 ("tail full lf last", Fh.LoopFilter.RefDeltas[VPA_LAST_FRAME], 0);
    Ok = Ok && ExpectI32 ("tail full lf golden", Fh.LoopFilter.RefDeltas[VPA_GOLDEN_FRAME], -3);
    Ok = Ok && ExpectI32 ("tail full lf mode 1", Fh.LoopFilter.ModeDeltas[1], 4);
    Ok = Ok && ExpectU32 ("tail full cdef damping", Fh.Cdef.Damping, 5u);
    Ok = Ok && ExpectU32 ("tail full cdef bits", Fh.Cdef.Bits, 2u);
    Ok = Ok && ExpectU32 ("tail full cdef y pri 3", Fh.Cdef.YPriStrength[3], 6u);
    Ok = Ok && ExpectU32 ("tail full cdef y sec 3", Fh.Cdef.YSecStrength[3], 3u);
    Ok = Ok && ExpectU32 ("tail full cdef uv sec 2", Fh.Cdef.UvSecStrength[2], 3u);
    Ok = Ok && ExpectU32 ("tail full lr y", Fh.Lr.FrameRestorationType[0], VPA_RESTORE_WIENER);
    Ok = Ok && ExpectU32 ("tail full lr u", Fh.Lr.FrameRestorationType[1], VPA_RESTORE_SWITCHABLE);
    Ok = Ok && ExpectU32 ("tail full lr v", Fh.Lr.FrameRestorationType[2], VPA_RESTORE_SGRPROJ);
    Ok = Ok && ExpectU32 ("tail full lr uses", Fh.Lr.UsesLr, 1u);
    Ok = Ok && ExpectU32 ("tail full lr chroma", Fh.Lr.UsesChromaLr, 1u);
    Ok = Ok && ExpectU32 ("tail full lr shift", Fh.Lr.UnitShift, 2u);
    Ok = Ok && ExpectU32 ("tail full lr size", Fh.Lr.LoopRestorationSize[0], 256u);
    Ok = Ok && ExpectU32 ("tail full lr chroma size", Fh.Lr.LoopRestorationSize[1], 128u);
    Ok = Ok && ExpectU32 ("tail full tx", Fh.TxMode, VPA_TX_MODE_SELECT);
    Ok = Ok && ExpectU32 ("tail full reduced tx", Fh.ReducedTxSet, 1u);
    Expect ("av1-tail-key-full", Ok);
  }

  /* 帧间帧：运动模式、参考帧运动矢量、参考方式、skip mode、warped motion 与
     三种全局运动模型。 */
  {
    Av1SeqBase (&Seq);
    memset (&Refs, 0, sizeof (Refs));
    for (I = 0u; I < VPA_NUM_REF_FRAMES; I++) {
      Refs.RefOrderHint[I] = I;
    }
    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_INTER;
    S.ShowFrame = 1u;
    S.AllowScreenContentTools = 0u;
    S.OrderHint = 8u;
    S.PrimaryRefFrame = 0u;
    S.RefreshFrameFlags = 0x01u;
    for (I = 0u; I < VPA_REFS_PER_FRAME; I++) {
      S.RefFrameIdx[I] = I;
    }
    S.AllowHighPrecisionMv = 1u;
    S.IsFilterSwitchable = 1u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("tail inter head rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    memset (&T, 0, sizeof (T));
    T.UniformTileSpacing = 1u;
    T.IsMotionModeSwitchable = 1u;
    T.UseRefFrameMvs = 1u;
    T.BaseQIdx = 100u;
    T.ReferenceSelect = 1u;
    T.SkipModePresent = 1u;
    T.AllowWarpedMotion = 1u;
    T.ReducedTxSet = 1u;
    T.GmIsGlobal[0] = 1u;
    T.GmIsTranslation[0] = 1u;
    T.GmParam[0][0] = 0;
    T.GmParam[0][1] = 1 << 13;
    T.GmIsGlobal[1] = 1u;
    T.GmIsRotZoom[1] = 1u;
    T.GmParam[1][2] = 1 << 16;
    T.GmParam[1][3] = 1 << 10;
    T.GmIsGlobal[2] = 1u;
    T.GmParam[2][2] = 1 << 16;
    T.GmParam[2][3] = 0;
    T.GmParam[2][4] = 0;
    T.GmParam[2][5] = 1 << 16;
    N = Av1FrameTailBuild (Buf, sizeof (Buf), &Seq, &Fh, &Refs, &T);
    Rc = VpaFrameHeaderParseRest (Buf, N, &Seq, &Refs, &Fh);
    Ok = Ok && ExpectU32 ("tail inter rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("tail inter motion mode", Fh.IsMotionModeSwitchable, 1u);
    Ok = Ok && ExpectU32 ("tail inter ref mvs", Fh.UseRefFrameMvs, 1u);
    Ok = Ok && ExpectU32 ("tail inter ref select", Fh.ReferenceSelect, 1u);
    Ok = Ok && ExpectU32 ("tail inter skip allowed", Fh.SkipModeAllowed, 1u);
    Ok = Ok && ExpectU32 ("tail inter skip present", Fh.SkipModePresent, 1u);
    Ok = Ok && ExpectU32 ("tail inter skip frame 0", Fh.SkipModeFrame[0], VPA_LAST_FRAME + 5u);
    Ok = Ok && ExpectU32 ("tail inter skip frame 1", Fh.SkipModeFrame[1], VPA_LAST_FRAME + 6u);
    Ok = Ok && ExpectU32 ("tail inter warped", Fh.AllowWarpedMotion, 1u);
    Ok = Ok && ExpectU32 ("tail inter reduced tx", Fh.ReducedTxSet, 1u);
    Ok = Ok && ExpectU32 ("tail inter tx", Fh.TxMode, VPA_TX_MODE_LARGEST);
    Ok = Ok && ExpectU32 ("tail inter gm 0 type", Fh.GlobalMotion.GmType[0], VPA_GM_TRANSLATION);
    Ok = Ok && ExpectI32 ("tail inter gm 0 param 0", Fh.GlobalMotion.Params[0][0], 0);
    Ok = Ok && ExpectI32 ("tail inter gm 0 param 1", Fh.GlobalMotion.Params[0][1], 1 << 13);
    Ok = Ok && ExpectU32 ("tail inter gm 1 type", Fh.GlobalMotion.GmType[1], VPA_GM_ROTZOOM);
    Ok = Ok && ExpectI32 ("tail inter gm 1 param 2", Fh.GlobalMotion.Params[1][2], 1 << 16);
    Ok = Ok && ExpectI32 ("tail inter gm 1 param 3", Fh.GlobalMotion.Params[1][3], 1 << 10);
    Ok = Ok && ExpectI32 ("tail inter gm 1 param 4", Fh.GlobalMotion.Params[1][4], -(1 << 10));
    Ok = Ok && ExpectI32 ("tail inter gm 1 param 5", Fh.GlobalMotion.Params[1][5], 1 << 16);
    Ok = Ok && ExpectU32 ("tail inter gm 2 type", Fh.GlobalMotion.GmType[2], VPA_GM_AFFINE);
    Ok = Ok && ExpectI32 ("tail inter gm 2 param 5", Fh.GlobalMotion.Params[2][5], 1 << 16);
    Ok = Ok && ExpectU32 ("tail inter gm 3 type", Fh.GlobalMotion.GmType[3], VPA_GM_IDENTITY);
    Ok = Ok && ExpectI32 ("tail inter lf last", Fh.LoopFilter.RefDeltas[VPA_LAST_FRAME], 0);
    Expect ("av1-tail-inter", Ok);
    /* GM 参数中途截断：去掉末尾两个字节，读到最后一个参数时报 TRUNC。 */
    Rc = VpaFrameHeaderParseRest (Buf, (N > 2u) ? (N - 2u) : N, &Seq, &Refs, &Fh);
    Ok = Ok && ExpectU32 ("tail inter gm trunc rc", (uint32_t)Rc, (uint32_t)VPA_ERR_TRUNC);
    Ok = Ok && ExpectAv1Str ("tail inter gm trunc field", Fh.Err.Field, "gm_params");
    Expect ("av1-tail-gm-trunc", Ok);
  }

  /* show_existing_frame 没有后半：Rest 直接返回，Stop 与 HeaderEndBits 不变。 */
  {
    Av1SeqBase (&Seq);
    memset (&Refs, 0, sizeof (Refs));
    memset (&S, 0, sizeof (S));
    S.ShowExisting = 1u;
    S.FrameToShowMapIdx = 3u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("tail existing head rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("tail existing stop", Fh.Stop, VPA_FRAME_STOP_EXISTING);
    Rc = VpaFrameHeaderParseRest (Buf, N, &Seq, &Refs, &Fh);
    Ok = Ok && ExpectU32 ("tail existing rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("tail existing stop after", Fh.Stop, VPA_FRAME_STOP_EXISTING);
    Ok = Ok && ExpectU32 ("tail existing end bits", (uint32_t)Fh.HeaderEndBits,
                          (uint32_t)Fh.HeaderBits);
    Expect ("av1-tail-existing", Ok);
  }

  /* skip mode 有后向参考：SkipModeFrame 取最近的前向与最早的后向。 */
  {
    Av1SeqBase (&Seq);
    memset (&Refs, 0, sizeof (Refs));
    for (I = 0u; I < VPA_NUM_REF_FRAMES; I++) {
      Refs.RefOrderHint[I] = I;
    }
    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_INTER;
    S.ShowFrame = 1u;
    S.AllowScreenContentTools = 0u;
    S.OrderHint = 4u;
    S.PrimaryRefFrame = 0u;
    S.RefreshFrameFlags = 0x01u;
    for (I = 0u; I < VPA_REFS_PER_FRAME; I++) {
      S.RefFrameIdx[I] = I;
    }
    S.AllowHighPrecisionMv = 1u;
    S.IsFilterSwitchable = 1u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("tail skip back head rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    memset (&T, 0, sizeof (T));
    T.UniformTileSpacing = 1u;
    T.BaseQIdx = 100u;
    T.ReferenceSelect = 1u;
    T.SkipModePresent = 1u;
    N = Av1FrameTailBuild (Buf, sizeof (Buf), &Seq, &Fh, &Refs, &T);
    Rc = VpaFrameHeaderParseRest (Buf, N, &Seq, &Refs, &Fh);
    Ok = Ok && ExpectU32 ("tail skip back rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("tail skip back allowed", Fh.SkipModeAllowed, 1u);
    Ok = Ok && ExpectU32 ("tail skip back frame 0", Fh.SkipModeFrame[0], VPA_LAST_FRAME + 3u);
    Ok = Ok && ExpectU32 ("tail skip back frame 1", Fh.SkipModeFrame[1], VPA_LAST_FRAME + 5u);
    Expect ("av1-tail-skip-backward", Ok);
  }

  /* 帧间帧，primary_ref_frame 不是 7：分段的 update_data 为 0、环路滤波的
     delta_enabled 为 0，两者都取参考槽保存的值。 */
  {
    Av1SeqBase (&Seq);
    memset (&Refs, 0, sizeof (Refs));
    Refs.SavedSegmentation[3].FeatureEnabled[0][VPA_SEG_LVL_ALT_Q] = 1u;
    Refs.SavedSegmentation[3].FeatureData[0][VPA_SEG_LVL_ALT_Q] = 20;
    Refs.SavedLoopFilter[3].RefDeltas[VPA_LAST_FRAME] = 7;
    Refs.SavedLoopFilter[3].ModeDeltas[0] = 2;
    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_INTER;
    S.ShowFrame = 1u;
    S.AllowScreenContentTools = 0u;
    S.OrderHint = 4u;
    S.PrimaryRefFrame = 0u;
    S.RefreshFrameFlags = 0x01u;
    for (I = 0u; I < VPA_REFS_PER_FRAME; I++) {
      S.RefFrameIdx[I] = I;
    }
    S.RefFrameIdx[0] = 3u;
    S.AllowHighPrecisionMv = 1u;
    S.IsFilterSwitchable = 1u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("tail load head rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    memset (&T, 0, sizeof (T));
    T.UniformTileSpacing = 1u;
    T.BaseQIdx = 100u;
    T.SegEnabled = 1u;
    T.SegUpdateMap = 0u;
    T.SegUpdateData = 0u;
    T.LfDeltaEnabled = 0u;
    N = Av1FrameTailBuild (Buf, sizeof (Buf), &Seq, &Fh, &Refs, &T);
    Rc = VpaFrameHeaderParseRest (Buf, N, &Seq, &Refs, &Fh);
    Ok = Ok && ExpectU32 ("tail load rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("tail load seg enabled", Fh.Segmentation.Enabled, 1u);
    Ok = Ok && ExpectU32 ("tail load update data", Fh.Segmentation.UpdateData, 0u);
    Ok = Ok && ExpectU32 ("tail load seg feature", Fh.Segmentation.FeatureEnabled[0][VPA_SEG_LVL_ALT_Q], 1u);
    Ok = Ok && ExpectI32 ("tail load seg value", Fh.Segmentation.FeatureData[0][VPA_SEG_LVL_ALT_Q], 20);
    Ok = Ok && ExpectI32 ("tail load lf last", Fh.LoopFilter.RefDeltas[VPA_LAST_FRAME], 7);
    Ok = Ok && ExpectI32 ("tail load lf mode", Fh.LoopFilter.ModeDeltas[0], 2);
    Expect ("av1-tail-load", Ok);
  }

  /* 关键帧，序列头带颗粒：写入完整的颗粒参数。 */
  {
    static const AV1_SEQ_SPEC k_grain = { 0u, 8u, 0u, 1u, 0u, 0u, 352u, 288u, 0u };
    uint8_t SeqBuf[256];
    size_t SeqN = Av1SeqBuild (SeqBuf, sizeof (SeqBuf), &k_grain);

    (void)VpaSeqHeaderParse (SeqBuf, SeqN, &Seq);
    memset (&Refs, 0, sizeof (Refs));
    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_KEY;
    S.ShowFrame = 1u;
    S.AllowScreenContentTools = 0u;
    S.OrderHint = 1u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("tail grain head rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    memset (&T, 0, sizeof (T));
    T.UniformTileSpacing = 1u;
    T.BaseQIdx = 50u;
    T.ApplyGrain = 1u;
    T.GrainSeed = 0x1234u;
    T.NumYPoints = 2u;
    T.PointYValue[0] = 16u;
    T.PointYScaling[0] = 32u;
    T.PointYValue[1] = 240u;
    T.PointYScaling[1] = 200u;
    T.NumCbPoints = 2u;
    T.PointCbValue[0] = 20u;
    T.PointCbScaling[0] = 40u;
    T.PointCbValue[1] = 200u;
    T.PointCbScaling[1] = 180u;
    T.NumCrPoints = 2u;
    T.PointCrValue[0] = 21u;
    T.PointCrScaling[0] = 41u;
    T.PointCrValue[1] = 201u;
    T.PointCrScaling[1] = 181u;
    T.GrainScalingMinus8 = 1u;
    T.ArCoeffLag = 2u;
    for (I = 0u; I < VPA_MAX_AR_COEFFS_Y; I++) {
      T.ArCoeffsYPlus128[I] = 128u + I;
    }
    for (I = 0u; I < VPA_MAX_AR_COEFFS_CHROMA; I++) {
      T.ArCoeffsCbPlus128[I] = 100u + I;
      T.ArCoeffsCrPlus128[I] = 60u + I;
    }
    T.ArCoeffShiftMinus6 = 1u;
    T.GrainScaleShift = 2u;
    T.CbMult = 10u;
    T.CbLumaMult = 20u;
    T.CbOffset = 30u;
    T.CrMult = 11u;
    T.CrLumaMult = 21u;
    T.CrOffset = 31u;
    T.OverlapFlag = 1u;
    T.ClipToRestrictedRange = 1u;
    N = Av1FrameTailBuild (Buf, sizeof (Buf), &Seq, &Fh, &Refs, &T);
    Rc = VpaFrameHeaderParseRest (Buf, N, &Seq, &Refs, &Fh);
    Ok = Ok && ExpectU32 ("tail grain rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("tail grain apply", Fh.FilmGrain.ApplyGrain, 1u);
    Ok = Ok && ExpectU32 ("tail grain update", Fh.FilmGrain.UpdateGrain, 1u);
    Ok = Ok && ExpectU32 ("tail grain seed", Fh.FilmGrain.GrainSeed, 0x1234u);
    Ok = Ok && ExpectU32 ("tail grain y points", Fh.FilmGrain.NumYPoints, 2u);
    Ok = Ok && ExpectU32 ("tail grain y value 1", Fh.FilmGrain.PointYValue[1], 240u);
    Ok = Ok && ExpectU32 ("tail grain cb points", Fh.FilmGrain.NumCbPoints, 2u);
    Ok = Ok && ExpectU32 ("tail grain cr scaling 1", Fh.FilmGrain.PointCrScaling[1], 181u);
    Ok = Ok && ExpectU32 ("tail grain lag", Fh.FilmGrain.ArCoeffLag, 2u);
    Ok = Ok && ExpectU32 ("tail grain ar y 11", Fh.FilmGrain.ArCoeffsYPlus128[11], 128u + 11u);
    Ok = Ok && ExpectU32 ("tail grain ar cb 12", Fh.FilmGrain.ArCoeffsCbPlus128[12], 100u + 12u);
    Ok = Ok && ExpectU32 ("tail grain ar cr 0", Fh.FilmGrain.ArCoeffsCrPlus128[0], 60u);
    Ok = Ok && ExpectU32 ("tail grain cb offset", Fh.FilmGrain.CbOffset, 30u);
    Ok = Ok && ExpectU32 ("tail grain overlap", Fh.FilmGrain.OverlapFlag, 1u);
    Ok = Ok && ExpectU32 ("tail grain clip", Fh.FilmGrain.ClipToRestrictedRange, 1u);
    Expect ("av1-tail-grain", Ok);
  }

  /* 帧间帧，update_grain 为 0：颗粒参数取参考槽保存的那一份，grain_seed 保留本帧的值。 */
  {
    static const AV1_SEQ_SPEC k_grain = { 0u, 8u, 0u, 1u, 0u, 0u, 352u, 288u, 0u };
    uint8_t SeqBuf[256];
    size_t SeqN = Av1SeqBuild (SeqBuf, sizeof (SeqBuf), &k_grain);

    (void)VpaSeqHeaderParse (SeqBuf, SeqN, &Seq);
    memset (&Refs, 0, sizeof (Refs));
    Refs.SavedFilmGrain[2].ApplyGrain = 1u;
    Refs.SavedFilmGrain[2].UpdateGrain = 1u;
    Refs.SavedFilmGrain[2].NumYPoints = 1u;
    Refs.SavedFilmGrain[2].PointYValue[0] = 128u;
    Refs.SavedFilmGrain[2].PointYScaling[0] = 64u;
    Refs.SavedFilmGrain[2].ArCoeffLag = 1u;
    Refs.SavedFilmGrain[2].ArCoeffsYPlus128[0] = 130u;
    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_INTER;
    S.ShowFrame = 1u;
    S.AllowScreenContentTools = 0u;
    S.OrderHint = 2u;
    S.PrimaryRefFrame = 0u;
    S.RefreshFrameFlags = 0x01u;
    for (I = 0u; I < VPA_REFS_PER_FRAME; I++) {
      S.RefFrameIdx[I] = I;
    }
    S.RefFrameIdx[0] = 2u;
    S.AllowHighPrecisionMv = 1u;
    S.IsFilterSwitchable = 1u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("tail grain load head rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    memset (&T, 0, sizeof (T));
    T.UniformTileSpacing = 1u;
    T.BaseQIdx = 50u;
    T.ApplyGrain = 1u;
    T.UpdateGrain = 0u;
    T.GrainRefIdx = 2u;
    T.GrainSeed = 0x5678u;
    N = Av1FrameTailBuild (Buf, sizeof (Buf), &Seq, &Fh, &Refs, &T);
    Rc = VpaFrameHeaderParseRest (Buf, N, &Seq, &Refs, &Fh);
    Ok = Ok && ExpectU32 ("tail grain load rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("tail grain load apply", Fh.FilmGrain.ApplyGrain, 1u);
    Ok = Ok && ExpectU32 ("tail grain load update", Fh.FilmGrain.UpdateGrain, 0u);
    Ok = Ok && ExpectU32 ("tail grain load seed", Fh.FilmGrain.GrainSeed, 0x5678u);
    Ok = Ok && ExpectU32 ("tail grain load y points", Fh.FilmGrain.NumYPoints, 1u);
    Ok = Ok && ExpectU32 ("tail grain load y value", Fh.FilmGrain.PointYValue[0], 128u);
    Ok = Ok && ExpectU32 ("tail grain load ar y", Fh.FilmGrain.ArCoeffsYPlus128[0], 130u);
    Expect ("av1-tail-grain-load", Ok);
  }

  /* 颗粒点数超过 DXVA 的数组：num_y_points 为 15 时拒绝。 */
  {
    static const AV1_SEQ_SPEC k_grain = { 0u, 8u, 0u, 1u, 0u, 0u, 352u, 288u, 0u };
    uint8_t SeqBuf[256];
    size_t SeqN = Av1SeqBuild (SeqBuf, sizeof (SeqBuf), &k_grain);

    (void)VpaSeqHeaderParse (SeqBuf, SeqN, &Seq);
    memset (&Refs, 0, sizeof (Refs));
    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_KEY;
    S.ShowFrame = 1u;
    S.AllowScreenContentTools = 0u;
    S.OrderHint = 1u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("tail grain reject head rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    memset (&T, 0, sizeof (T));
    T.UniformTileSpacing = 1u;
    T.BaseQIdx = 50u;
    T.ApplyGrain = 1u;
    T.GrainSeed = 1u;
    T.NumYPoints = 15u;
    N = Av1FrameTailBuild (Buf, sizeof (Buf), &Seq, &Fh, &Refs, &T);
    Rc = VpaFrameHeaderParseRest (Buf, N, &Seq, &Refs, &Fh);
    Ok = Ok && ExpectU32 ("tail grain reject rc", (uint32_t)Rc, (uint32_t)VPA_ERR_CONFORM);
    Ok = Ok && ExpectAv1Str ("tail grain reject field", Fh.Err.Field, "num_y_points");
    Ok = Ok && ExpectU32 ("tail grain reject value", Fh.Err.Value, 15u);
    Expect ("av1-tail-grain-reject", Ok);
  }

  /* 颗粒点值必须严格递增：point_y_value、point_cb_value、point_cr_value 各一例非递增。 */
  {
    static const AV1_SEQ_SPEC k_grain = { 0u, 8u, 0u, 1u, 0u, 0u, 352u, 288u, 0u };
    static const char *k_fields[3] = { "point_y_value", "point_cb_value", "point_cr_value" };
    uint8_t SeqBuf[256];
    size_t SeqN = Av1SeqBuild (SeqBuf, sizeof (SeqBuf), &k_grain);
    uint32_t Case;

    (void)VpaSeqHeaderParse (SeqBuf, SeqN, &Seq);
    for (Case = 0u; Case < 3u; Case++) {
      memset (&Refs, 0, sizeof (Refs));
      memset (&S, 0, sizeof (S));
      S.FrameType = VPA_FRAME_TYPE_KEY;
      S.ShowFrame = 1u;
      S.AllowScreenContentTools = 0u;
      S.OrderHint = 1u;
      N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
      Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
      Ok = ExpectU32 ("tail grain point head rc", (uint32_t)Rc, (uint32_t)VPA_OK);
      memset (&T, 0, sizeof (T));
      T.UniformTileSpacing = 1u;
      T.BaseQIdx = 50u;
      T.ApplyGrain = 1u;
      T.GrainSeed = 1u;
      if (Case == 0u) {
        T.NumYPoints = 2u;
        T.PointYValue[0] = 10u;
        T.PointYValue[1] = 10u;
        T.PointYScaling[0] = 1u;
        T.PointYScaling[1] = 2u;
      } else if (Case == 1u) {
        T.NumYPoints = 1u;
        T.PointYValue[0] = 10u;
        T.PointYScaling[0] = 1u;
        T.NumCbPoints = 2u;
        T.PointCbValue[0] = 10u;
        T.PointCbValue[1] = 5u;
        T.PointCbScaling[0] = 1u;
        T.PointCbScaling[1] = 2u;
      } else {
        T.NumYPoints = 1u;
        T.PointYValue[0] = 10u;
        T.PointYScaling[0] = 1u;
        T.NumCrPoints = 2u;
        T.PointCrValue[0] = 10u;
        T.PointCrValue[1] = 5u;
        T.PointCrScaling[0] = 1u;
        T.PointCrScaling[1] = 2u;
      }
      N = Av1FrameTailBuild (Buf, sizeof (Buf), &Seq, &Fh, &Refs, &T);
      Rc = VpaFrameHeaderParseRest (Buf, N, &Seq, &Refs, &Fh);
      Ok = Ok && ExpectU32 ("tail grain point rc", (uint32_t)Rc, (uint32_t)VPA_ERR_CONFORM);
      Ok = Ok && ExpectAv1Str ("tail grain point field", Fh.Err.Field, k_fields[Case]);
      Expect ("av1-tail-grain-point-order", Ok);
    }
  }

  /* film_grain_params_ref_idx 不是本帧的参考：拒绝。 */
  {
    static const AV1_SEQ_SPEC k_grain = { 0u, 8u, 0u, 1u, 0u, 0u, 352u, 288u, 0u };
    uint8_t SeqBuf[256];
    size_t SeqN = Av1SeqBuild (SeqBuf, sizeof (SeqBuf), &k_grain);

    (void)VpaSeqHeaderParse (SeqBuf, SeqN, &Seq);
    memset (&Refs, 0, sizeof (Refs));
    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_INTER;
    S.ShowFrame = 1u;
    S.AllowScreenContentTools = 0u;
    S.OrderHint = 2u;
    S.PrimaryRefFrame = 0u;
    S.RefreshFrameFlags = 0x01u;
    for (I = 0u; I < VPA_REFS_PER_FRAME; I++) {
      S.RefFrameIdx[I] = I;
    }
    S.AllowHighPrecisionMv = 1u;
    S.IsFilterSwitchable = 1u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("tail grain ref head rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    memset (&T, 0, sizeof (T));
    T.UniformTileSpacing = 1u;
    T.BaseQIdx = 50u;
    T.ApplyGrain = 1u;
    T.GrainSeed = 1u;
    T.UpdateGrain = 0u;
    T.GrainRefIdx = 7u;
    N = Av1FrameTailBuild (Buf, sizeof (Buf), &Seq, &Fh, &Refs, &T);
    Rc = VpaFrameHeaderParseRest (Buf, N, &Seq, &Refs, &Fh);
    Ok = Ok && ExpectU32 ("tail grain ref rc", (uint32_t)Rc, (uint32_t)VPA_ERR_CONFORM);
    Ok = Ok && ExpectAv1Str ("tail grain ref field", Fh.Err.Field,
                             "film_grain_params_ref_idx");
    Ok = Ok && ExpectU32 ("tail grain ref value", Fh.Err.Value, 7u);
    Expect ("av1-tail-grain-ref-reject", Ok);
  }

  /* 均匀 2×2 tile：列与行的 log2 各加一档，context_update_tile_id 与长度字段都读到。 */
  {
    Av1SeqBase (&Seq);
    memset (&Refs, 0, sizeof (Refs));
    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_KEY;
    S.ShowFrame = 1u;
    S.AllowScreenContentTools = 0u;
    S.OrderHint = 3u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("tail tile uniform head rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    memset (&T, 0, sizeof (T));
    T.UniformTileSpacing = 1u;
    T.TileColsLog2 = 1u;
    T.TileRowsLog2 = 1u;
    T.ContextUpdateTileId = 2u;
    T.TileSizeBytesMinus1 = 1u;
    N = Av1FrameTailBuild (Buf, sizeof (Buf), &Seq, &Fh, &Refs, &T);
    Rc = VpaFrameHeaderParseRest (Buf, N, &Seq, &Refs, &Fh);
    Ok = Ok && ExpectU32 ("tail tile uniform rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("tail tile uniform cols", Fh.Tile.TileCols, 2u);
    Ok = Ok && ExpectU32 ("tail tile uniform rows", Fh.Tile.TileRows, 2u);
    Ok = Ok && ExpectU32 ("tail tile uniform col log2", Fh.Tile.TileColsLog2, 1u);
    Ok = Ok && ExpectU32 ("tail tile uniform row log2", Fh.Tile.TileRowsLog2, 1u);
    Ok = Ok && ExpectU32 ("tail tile uniform col start 0", Fh.Tile.MiColStarts[0], 0u);
    Ok = Ok && ExpectU32 ("tail tile uniform col start 1", Fh.Tile.MiColStarts[1], 48u);
    Ok = Ok && ExpectU32 ("tail tile uniform col start 2", Fh.Tile.MiColStarts[2], 88u);
    Ok = Ok && ExpectU32 ("tail tile uniform row start 1", Fh.Tile.MiRowStarts[1], 48u);
    Ok = Ok && ExpectU32 ("tail tile uniform row start 2", Fh.Tile.MiRowStarts[2], 72u);
    Ok = Ok && ExpectU32 ("tail tile uniform context", Fh.Tile.ContextUpdateTileId, 2u);
    Ok = Ok && ExpectU32 ("tail tile uniform size bytes", Fh.Tile.TileSizeBytes, 2u);
    Expect ("av1-tail-tile-uniform", Ok);
  }

  /* 非均匀 tile：3 列（各 2 个超块）× 1 行。 */
  {
    Av1SeqBase (&Seq);
    memset (&Refs, 0, sizeof (Refs));
    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_KEY;
    S.ShowFrame = 1u;
    S.AllowScreenContentTools = 0u;
    S.OrderHint = 3u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("tail tile nonuniform head rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    memset (&T, 0, sizeof (T));
    T.UniformTileSpacing = 0u;
    T.WidthInSbsMinus1[0] = 1u;
    T.WidthInSbsMinus1[1] = 1u;
    T.WidthInSbsMinus1[2] = 1u;
    T.HeightInSbsMinus1[0] = 4u;
    T.ContextUpdateTileId = 1u;
    T.TileSizeBytesMinus1 = 0u;
    N = Av1FrameTailBuild (Buf, sizeof (Buf), &Seq, &Fh, &Refs, &T);
    Rc = VpaFrameHeaderParseRest (Buf, N, &Seq, &Refs, &Fh);
    Ok = Ok && ExpectU32 ("tail tile nonuniform rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("tail tile nonuniform cols", Fh.Tile.TileCols, 3u);
    Ok = Ok && ExpectU32 ("tail tile nonuniform rows", Fh.Tile.TileRows, 1u);
    Ok = Ok && ExpectU32 ("tail tile nonuniform col log2", Fh.Tile.TileColsLog2, 2u);
    Ok = Ok && ExpectU32 ("tail tile nonuniform col start 1", Fh.Tile.MiColStarts[1], 32u);
    Ok = Ok && ExpectU32 ("tail tile nonuniform col start 2", Fh.Tile.MiColStarts[2], 64u);
    Ok = Ok && ExpectU32 ("tail tile nonuniform col start 3", Fh.Tile.MiColStarts[3], 88u);
    Ok = Ok && ExpectU32 ("tail tile nonuniform row start 1", Fh.Tile.MiRowStarts[1], 72u);
    Ok = Ok && ExpectU32 ("tail tile nonuniform context", Fh.Tile.ContextUpdateTileId, 1u);
    Ok = Ok && ExpectU32 ("tail tile nonuniform size bytes", Fh.Tile.TileSizeBytes, 1u);
    Expect ("av1-tail-tile-nonuniform", Ok);
  }

  /* 后半截断：无损关键帧的后半只有 3 个字节时停在 base_q_idx 中间。 */
  {
    Av1SeqBase (&Seq);
    memset (&Refs, 0, sizeof (Refs));
    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_KEY;
    S.ShowFrame = 1u;
    S.AllowScreenContentTools = 0u;
    S.OrderHint = 5u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("tail trunc head rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    memset (&T, 0, sizeof (T));
    T.UniformTileSpacing = 1u;
    N = Av1FrameTailBuild (Buf, sizeof (Buf), &Seq, &Fh, &Refs, &T);
    Ok = Ok && ExpectU32 ("tail trunc bytes", (uint32_t)(N > 3u), 1u);
    Rc = VpaFrameHeaderParseRest (Buf, 3u, &Seq, &Refs, &Fh);
    Ok = Ok && ExpectU32 ("tail trunc rc", (uint32_t)Rc, (uint32_t)VPA_ERR_TRUNC);
    Ok = Ok && ExpectAv1Str ("tail trunc field", Fh.Err.Field, "base_q_idx");
    Ok = Ok && ExpectU32 ("tail trunc pos", (uint32_t)Fh.Err.Pos, 20u);
    Expect ("av1-tail-trunc", Ok);
  }
}

/* tile 组：单 tile、均匀 2×2、部分组、整帧 OBU 与四种拒绝。 */
static void
TestAv1TileGroup (void)
{
  uint8_t Buf[1024];
  uint8_t TgBuf[1024];
  VPA_SEQ_HEADER Seq;
  VPA_REF_STATE Refs;
  VPA_FRAME_HEADER Fh;
  AV1_FRAME_SPEC S;
  AV1_TAIL T;
  VPA_TILE_GROUP Tg;
  VPA_OBU Obu;
  size_t N;
  size_t TgN;
  size_t Sizes[128];
  uint32_t I;
  int Ok = 1;
  int Rc;

  g_why[0] = '\0';

  /* 单 tile：没有起止标志，整段载荷都是这一 tile。 */
  {
    Av1SeqBase (&Seq);
    memset (&Refs, 0, sizeof (Refs));
    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_KEY;
    S.ShowFrame = 1u;
    S.AllowScreenContentTools = 0u;
    S.OrderHint = 1u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    memset (&T, 0, sizeof (T));
    T.UniformTileSpacing = 1u;
    N = Av1FrameTailBuild (Buf, sizeof (Buf), &Seq, &Fh, &Refs, &T);
    Rc = VpaFrameHeaderParseRest (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("tilegroup one head rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    memset (TgBuf, 0x5a, 5);
    Rc = VpaTileGroupParse (TgBuf, 5u, &Fh.Tile, 0u, &Tg);
    Ok = Ok && ExpectU32 ("tilegroup one rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("tilegroup one count", Tg.TileCount, 1u);
    Ok = Ok && ExpectU32 ("tilegroup one num", Tg.NumTiles, 1u);
    Ok = Ok && ExpectU32 ("tilegroup one offset", (uint32_t)Tg.Tile[0].Offset, 0u);
    Ok = Ok && ExpectU32 ("tilegroup one bytes", (uint32_t)Tg.Tile[0].Bytes, 5u);
    Expect ("av1-tilegroup-one", Ok);
  }

  /* 均匀 2×2：前三个 tile 带长度字段，最后一个取剩余字节。 */
  {
    static const size_t k_sizes[4] = { 3u, 4u, 5u, 6u };
    Av1SeqBase (&Seq);
    memset (&Refs, 0, sizeof (Refs));
    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_KEY;
    S.ShowFrame = 1u;
    S.AllowScreenContentTools = 0u;
    S.OrderHint = 1u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    memset (&T, 0, sizeof (T));
    T.UniformTileSpacing = 1u;
    T.TileColsLog2 = 1u;
    T.TileRowsLog2 = 1u;
    T.ContextUpdateTileId = 0u;
    T.TileSizeBytesMinus1 = 1u;
    N = Av1FrameTailBuild (Buf, sizeof (Buf), &Seq, &Fh, &Refs, &T);
    Rc = VpaFrameHeaderParseRest (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("tilegroup multi head rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    TgN = Av1TileGroupBuild (TgBuf, sizeof (TgBuf), &Fh.Tile, 0u, 0u, 3u, k_sizes);
    Rc = VpaTileGroupParse (TgBuf, TgN, &Fh.Tile, 0u, &Tg);
    Ok = Ok && ExpectU32 ("tilegroup multi rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("tilegroup multi count", Tg.TileCount, 4u);
    Ok = Ok && ExpectU32 ("tilegroup multi offset 0", (uint32_t)Tg.Tile[0].Offset, 3u);
    Ok = Ok && ExpectU32 ("tilegroup multi offset 1", (uint32_t)Tg.Tile[1].Offset, 8u);
    Ok = Ok && ExpectU32 ("tilegroup multi offset 2", (uint32_t)Tg.Tile[2].Offset, 14u);
    Ok = Ok && ExpectU32 ("tilegroup multi offset 3", (uint32_t)Tg.Tile[3].Offset, 19u);
    Ok = Ok && ExpectU32 ("tilegroup multi bytes 3", (uint32_t)Tg.Tile[3].Bytes, 6u);
    Ok = Ok && ExpectU32 ("tilegroup multi row 2", Tg.Tile[2].Row, 1u);
    Ok = Ok && ExpectU32 ("tilegroup multi col 1", Tg.Tile[1].Column, 1u);
    Ok = Ok && ExpectU32 ("tilegroup multi total", (uint32_t)TgN, 25u);
    Expect ("av1-tilegroup-multi", Ok);
  }

  /* 部分组：起止标志为 1，只含第 1、2 个 tile。 */
  {
    static const size_t k_sizes[2] = { 4u, 5u };
    Av1SeqBase (&Seq);
    memset (&Refs, 0, sizeof (Refs));
    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_KEY;
    S.ShowFrame = 1u;
    S.AllowScreenContentTools = 0u;
    S.OrderHint = 1u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    memset (&T, 0, sizeof (T));
    T.UniformTileSpacing = 1u;
    T.TileColsLog2 = 1u;
    T.TileRowsLog2 = 1u;
    T.ContextUpdateTileId = 0u;
    T.TileSizeBytesMinus1 = 1u;
    N = Av1FrameTailBuild (Buf, sizeof (Buf), &Seq, &Fh, &Refs, &T);
    Rc = VpaFrameHeaderParseRest (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("tilegroup part head rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    TgN = Av1TileGroupBuild (TgBuf, sizeof (TgBuf), &Fh.Tile, 1u, 1u, 2u, k_sizes);
    Rc = VpaTileGroupParse (TgBuf, TgN, &Fh.Tile, 0u, &Tg);
    Ok = Ok && ExpectU32 ("tilegroup part rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("tilegroup part start", Tg.TgStart, 1u);
    Ok = Ok && ExpectU32 ("tilegroup part end", Tg.TgEnd, 2u);
    Ok = Ok && ExpectU32 ("tilegroup part count", Tg.TileCount, 2u);
    Ok = Ok && ExpectU32 ("tilegroup part num 0", Tg.Tile[0].TileNum, 1u);
    Ok = Ok && ExpectU32 ("tilegroup part offset 0", (uint32_t)Tg.Tile[0].Offset, 3u);
    Ok = Ok && ExpectU32 ("tilegroup part offset 1", (uint32_t)Tg.Tile[1].Offset, 7u);
    Ok = Ok && ExpectU32 ("tilegroup part row 1", Tg.Tile[1].Row, 1u);
    Ok = Ok && ExpectU32 ("tilegroup part col 1", Tg.Tile[1].Column, 0u);
    Expect ("av1-tilegroup-partial", Ok);
  }

  /* 整帧 OBU：帧头按字节对齐之后是 tile 组。 */
  {
    static const size_t k_sizes[4] = { 3u, 4u, 5u, 6u };
    size_t HeaderBytes;
    Av1SeqBase (&Seq);
    memset (&Refs, 0, sizeof (Refs));
    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_KEY;
    S.ShowFrame = 1u;
    S.AllowScreenContentTools = 0u;
    S.OrderHint = 1u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    memset (&T, 0, sizeof (T));
    T.UniformTileSpacing = 1u;
    T.TileColsLog2 = 1u;
    T.TileRowsLog2 = 1u;
    T.ContextUpdateTileId = 0u;
    T.TileSizeBytesMinus1 = 1u;
    N = Av1FrameTailBuild (Buf, sizeof (Buf), &Seq, &Fh, &Refs, &T);
    Rc = VpaFrameHeaderParseRest (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("tilegroup frame head rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    HeaderBytes = (Fh.HeaderEndBits + 7u) / 8u;
    TgN = Av1TileGroupBuild (TgBuf, sizeof (TgBuf), &Fh.Tile, 0u, 0u, 3u, k_sizes);
    /* 帧头的 trailing_one_bit 换成 byte_alignment 的 0，再接 tile 组。 */
    if ((Fh.HeaderEndBits & 7u) != 0u) {
      Buf[Fh.HeaderEndBits >> 3] &= (uint8_t)(0xffu << (8u - (Fh.HeaderEndBits & 7u)));
    }
    memcpy (Buf + HeaderBytes, TgBuf, TgN);
    memset (&Obu, 0, sizeof (Obu));
    Obu.Type = VPA_OBU_FRAME;
    Obu.Payload = Buf;
    Obu.Size = (uint32_t)(HeaderBytes + TgN);
    Rc = VpaTileGroupFromFrameObu (&Obu, &Fh, &Tg);
    Ok = Ok && ExpectU32 ("tilegroup frame rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("tilegroup frame count", Tg.TileCount, 4u);
    Ok = Ok && ExpectU32 ("tilegroup frame offset 1", (uint32_t)Tg.Tile[1].Offset, 8u);
    Ok = Ok && ExpectU32 ("tilegroup frame bytes 3", (uint32_t)Tg.Tile[3].Bytes, 6u);
    Expect ("av1-tilegroup-frame-obu", Ok);
  }

  /* 独立的 tile 组 OBU：类型不对时拒绝，类型对时从载荷开头解析。 */
  {
    static const size_t k_sizes[4] = { 3u, 4u, 5u, 6u };
    Av1SeqBase (&Seq);
    memset (&Refs, 0, sizeof (Refs));
    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_KEY;
    S.ShowFrame = 1u;
    S.AllowScreenContentTools = 0u;
    S.OrderHint = 1u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    memset (&T, 0, sizeof (T));
    T.UniformTileSpacing = 1u;
    T.TileColsLog2 = 1u;
    T.TileRowsLog2 = 1u;
    T.ContextUpdateTileId = 0u;
    T.TileSizeBytesMinus1 = 1u;
    N = Av1FrameTailBuild (Buf, sizeof (Buf), &Seq, &Fh, &Refs, &T);
    Rc = VpaFrameHeaderParseRest (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("tilegroup obu head rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    memset (&Obu, 0, sizeof (Obu));
    Obu.Type = VPA_OBU_FRAME_HEADER;
    Obu.Payload = TgBuf;
    Obu.Size = 0u;
    Rc = VpaTileGroupFromObu (&Obu, &Fh, &Tg);
    Ok = Ok && ExpectU32 ("tilegroup obu type rc", (uint32_t)Rc, (uint32_t)VPA_ERR_OBU);
    TgN = Av1TileGroupBuild (TgBuf, sizeof (TgBuf), &Fh.Tile, 0u, 0u, 3u, k_sizes);
    Obu.Type = VPA_OBU_TILE_GROUP;
    Obu.Payload = TgBuf;
    Obu.Size = (uint32_t)TgN;
    Rc = VpaTileGroupFromObu (&Obu, &Fh, &Tg);
    Ok = Ok && ExpectU32 ("tilegroup obu rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("tilegroup obu count", Tg.TileCount, 4u);
    Ok = Ok && ExpectU32 ("tilegroup obu offset 2", (uint32_t)Tg.Tile[2].Offset, 14u);
    Expect ("av1-tilegroup-obu", Ok);
  }

  /* 拒绝：tg_end 越界（非均匀 3 列、tile 位宽 2 位）。 */
  {
    AV1_WRITER W;
    Av1SeqBase (&Seq);
    memset (&Refs, 0, sizeof (Refs));
    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_KEY;
    S.ShowFrame = 1u;
    S.AllowScreenContentTools = 0u;
    S.OrderHint = 1u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    memset (&T, 0, sizeof (T));
    T.UniformTileSpacing = 0u;
    T.WidthInSbsMinus1[0] = 1u;
    T.WidthInSbsMinus1[1] = 1u;
    T.WidthInSbsMinus1[2] = 1u;
    T.HeightInSbsMinus1[0] = 4u;
    T.ContextUpdateTileId = 0u;
    T.TileSizeBytesMinus1 = 0u;
    N = Av1FrameTailBuild (Buf, sizeof (Buf), &Seq, &Fh, &Refs, &T);
    Rc = VpaFrameHeaderParseRest (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("tilegroup reject end head rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Av1WInit (&W, TgBuf, sizeof (TgBuf));
    Av1WPutBits (&W, 1u, 1u);
    Av1WPutBits (&W, 0u, 2u);
    Av1WPutBits (&W, 3u, 2u);
    while ((W.BitPos & 7u) != 0u) {
      Av1WPutBits (&W, 0u, 1u);
    }
    Rc = VpaTileGroupParse (TgBuf, (W.BitPos + 7u) / 8u, &Fh.Tile, 0u, &Tg);
    Ok = Ok && ExpectU32 ("tilegroup reject end rc", (uint32_t)Rc, (uint32_t)VPA_ERR_CONFORM);
    Ok = Ok && ExpectAv1Str ("tilegroup reject end field", Tg.Err.Field, "tg_end");
    Ok = Ok && ExpectU32 ("tilegroup reject end value", Tg.Err.Value, 3u);
    Av1WInit (&W, TgBuf, sizeof (TgBuf));
    Av1WPutBits (&W, 1u, 1u);
    Av1WPutBits (&W, 2u, 2u);
    Av1WPutBits (&W, 1u, 2u);
    while ((W.BitPos & 7u) != 0u) {
      Av1WPutBits (&W, 0u, 1u);
    }
    Rc = VpaTileGroupParse (TgBuf, (W.BitPos + 7u) / 8u, &Fh.Tile, 0u, &Tg);
    Ok = Ok && ExpectU32 ("tilegroup reject start rc", (uint32_t)Rc, (uint32_t)VPA_ERR_CONFORM);
    Ok = Ok && ExpectAv1Str ("tilegroup reject start field", Tg.Err.Field, "tg_start");
    Ok = Ok && ExpectU32 ("tilegroup reject start value", Tg.Err.Value, 2u);
    Expect ("av1-tilegroup-reject-end", Ok);
  }

  /* 拒绝：tile 长度超过剩余字节。 */
  {
    AV1_WRITER W;
    Av1SeqBase (&Seq);
    memset (&Refs, 0, sizeof (Refs));
    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_KEY;
    S.ShowFrame = 1u;
    S.AllowScreenContentTools = 0u;
    S.OrderHint = 1u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    memset (&T, 0, sizeof (T));
    T.UniformTileSpacing = 1u;
    T.TileColsLog2 = 1u;
    T.TileRowsLog2 = 1u;
    T.ContextUpdateTileId = 0u;
    T.TileSizeBytesMinus1 = 1u;
    N = Av1FrameTailBuild (Buf, sizeof (Buf), &Seq, &Fh, &Refs, &T);
    Rc = VpaFrameHeaderParseRest (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("tilegroup reject size head rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Av1WInit (&W, TgBuf, sizeof (TgBuf));
    Av1WPutBits (&W, 0u, 1u);
    while ((W.BitPos & 7u) != 0u) {
      Av1WPutBits (&W, 0u, 1u);
    }
    Av1WPutBits (&W, 100u, 8u);
    Av1WPutBits (&W, 0u, 8u);
    Av1WPutBits (&W, 0u, 8u);
    Av1WPutBits (&W, 0u, 8u);
    Av1WPutBits (&W, 0u, 8u);
    Rc = VpaTileGroupParse (TgBuf, (W.BitPos + 7u) / 8u, &Fh.Tile, 0u, &Tg);
    Ok = Ok && ExpectU32 ("tilegroup reject size rc", (uint32_t)Rc, (uint32_t)VPA_ERR_CONFORM);
    Ok = Ok && ExpectAv1Str ("tilegroup reject size field", Tg.Err.Field, "tile_size_minus_1");
    Ok = Ok && ExpectU32 ("tilegroup reject size value", Tg.Err.Value, 100u);
    Expect ("av1-tilegroup-reject-size", Ok);
  }

  /* 拒绝：字节对齐的补位不是 0。 */
  {
    AV1_WRITER W;
    Av1SeqBase (&Seq);
    memset (&Refs, 0, sizeof (Refs));
    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_KEY;
    S.ShowFrame = 1u;
    S.AllowScreenContentTools = 0u;
    S.OrderHint = 1u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    memset (&T, 0, sizeof (T));
    T.UniformTileSpacing = 1u;
    T.TileColsLog2 = 1u;
    T.TileRowsLog2 = 1u;
    T.ContextUpdateTileId = 0u;
    T.TileSizeBytesMinus1 = 1u;
    N = Av1FrameTailBuild (Buf, sizeof (Buf), &Seq, &Fh, &Refs, &T);
    Rc = VpaFrameHeaderParseRest (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("tilegroup reject align head rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Av1WInit (&W, TgBuf, sizeof (TgBuf));
    Av1WPutBits (&W, 0u, 1u);
    Av1WPutBits (&W, 1u, 1u);
    while ((W.BitPos & 7u) != 0u) {
      Av1WPutBits (&W, 0u, 1u);
    }
    Av1WPutBits (&W, 0u, 8u);
    Rc = VpaTileGroupParse (TgBuf, (W.BitPos + 7u) / 8u, &Fh.Tile, 0u, &Tg);
    Ok = Ok && ExpectU32 ("tilegroup reject align rc", (uint32_t)Rc, (uint32_t)VPA_ERR_CONFORM);
    Ok = Ok && ExpectAv1Str ("tilegroup reject align field", Tg.Err.Field,
                             "tile_group.byte_alignment");
    Expect ("av1-tilegroup-reject-align", Ok);
  }

  /* 拒绝：整帧 OBU 里出现 tile_start_and_end_present_flag。 */
  {
    static const size_t k_sizes[2] = { 4u, 5u };
    size_t HeaderBytes;
    Av1SeqBase (&Seq);
    memset (&Refs, 0, sizeof (Refs));
    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_KEY;
    S.ShowFrame = 1u;
    S.AllowScreenContentTools = 0u;
    S.OrderHint = 1u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    memset (&T, 0, sizeof (T));
    T.UniformTileSpacing = 1u;
    T.TileColsLog2 = 1u;
    T.TileRowsLog2 = 1u;
    T.ContextUpdateTileId = 0u;
    T.TileSizeBytesMinus1 = 1u;
    N = Av1FrameTailBuild (Buf, sizeof (Buf), &Seq, &Fh, &Refs, &T);
    Rc = VpaFrameHeaderParseRest (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("tilegroup reject frame head rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    HeaderBytes = (Fh.HeaderEndBits + 7u) / 8u;
    TgN = Av1TileGroupBuild (TgBuf, sizeof (TgBuf), &Fh.Tile, 1u, 1u, 2u, k_sizes);
    if ((Fh.HeaderEndBits & 7u) != 0u) {
      Buf[Fh.HeaderEndBits >> 3] &= (uint8_t)(0xffu << (8u - (Fh.HeaderEndBits & 7u)));
    }
    memcpy (Buf + HeaderBytes, TgBuf, TgN);
    memset (&Obu, 0, sizeof (Obu));
    Obu.Type = VPA_OBU_FRAME;
    Obu.Payload = Buf;
    Obu.Size = (uint32_t)(HeaderBytes + TgN);
    Rc = VpaTileGroupFromFrameObu (&Obu, &Fh, &Tg);
    Ok = Ok && ExpectU32 ("tilegroup reject frame rc", (uint32_t)Rc, (uint32_t)VPA_ERR_CONFORM);
    Ok = Ok && ExpectAv1Str ("tilegroup reject frame field", Tg.Err.Field,
                             "tile_start_and_end_present_flag");
    Expect ("av1-tilegroup-reject-frame", Ok);
  }

  /* 4096 宽的 key frame：64 列 tile，每列一个超块。 */
  {
    static const AV1_SEQ_SPEC k_wide = { 0u, 8u, 0u, 0u, 0u, 0u, 4096u, 64u, 0u };
    uint8_t SeqBuf[256];
    size_t SeqN = Av1SeqBuild (SeqBuf, sizeof (SeqBuf), &k_wide);

    (void)VpaSeqHeaderParse (SeqBuf, SeqN, &Seq);
    memset (&Refs, 0, sizeof (Refs));
    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_KEY;
    S.ShowFrame = 1u;
    S.OrderHint = 1u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    memset (&T, 0, sizeof (T));
    T.UniformTileSpacing = 1u;
    T.TileColsLog2 = 6u;
    T.TileRowsLog2 = 0u;
    T.ContextUpdateTileId = 63u;
    T.TileSizeBytesMinus1 = 0u;
    N = Av1FrameTailBuild (Buf, sizeof (Buf), &Seq, &Fh, &Refs, &T);
    Rc = VpaFrameHeaderParseRest (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("tilegroup 64col head rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("tilegroup 64col cols", Fh.Tile.TileCols, 64u);
    Ok = Ok && ExpectU32 ("tilegroup 64col rows", Fh.Tile.TileRows, 1u);
    for (I = 0u; I < 64u; I++) {
      Sizes[I] = 1u;
    }
    TgN = Av1TileGroupBuild (TgBuf, sizeof (TgBuf), &Fh.Tile, 1u, 0u, 63u, Sizes);
    Rc = VpaTileGroupParse (TgBuf, TgN, &Fh.Tile, 0u, &Tg);
    Ok = Ok && ExpectU32 ("tilegroup 64col rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("tilegroup 64col count", Tg.TileCount, 64u);
    Ok = Ok && ExpectU32 ("tilegroup 64col offset 0", (uint32_t)Tg.Tile[0].Offset, 3u);
    Ok = Ok && ExpectU32 ("tilegroup 64col offset 63", (uint32_t)Tg.Tile[63].Offset, 128u);
    Ok = Ok && ExpectU32 ("tilegroup 64col col 63", Tg.Tile[63].Column, 63u);
    Ok = Ok && ExpectU32 ("tilegroup 64col bytes 63", (uint32_t)Tg.Tile[63].Bytes, 1u);
    Ok = Ok && ExpectU32 ("tilegroup 64col total", (uint32_t)TgN, 129u);
    Expect ("av1-tilegroup-64col", Ok);
  }

  /* 4096×128 的 key frame：64 列 × 2 行，共 128 个 tile。 */
  {
    static const AV1_SEQ_SPEC k_wide2 = { 0u, 8u, 0u, 0u, 0u, 0u, 4096u, 128u, 0u };
    uint8_t SeqBuf[256];
    size_t SeqN = Av1SeqBuild (SeqBuf, sizeof (SeqBuf), &k_wide2);

    (void)VpaSeqHeaderParse (SeqBuf, SeqN, &Seq);
    memset (&Refs, 0, sizeof (Refs));
    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_KEY;
    S.ShowFrame = 1u;
    S.OrderHint = 1u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    memset (&T, 0, sizeof (T));
    T.UniformTileSpacing = 1u;
    T.TileColsLog2 = 6u;
    T.TileRowsLog2 = 1u;
    T.ContextUpdateTileId = 127u;
    T.TileSizeBytesMinus1 = 0u;
    N = Av1FrameTailBuild (Buf, sizeof (Buf), &Seq, &Fh, &Refs, &T);
    Rc = VpaFrameHeaderParseRest (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("tilegroup 128 head rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("tilegroup 128 cols", Fh.Tile.TileCols, 64u);
    Ok = Ok && ExpectU32 ("tilegroup 128 rows", Fh.Tile.TileRows, 2u);
    for (I = 0u; I < 128u; I++) {
      Sizes[I] = 1u;
    }
    TgN = Av1TileGroupBuild (TgBuf, sizeof (TgBuf), &Fh.Tile, 1u, 0u, 127u, Sizes);
    Rc = VpaTileGroupParse (TgBuf, TgN, &Fh.Tile, 0u, &Tg);
    Ok = Ok && ExpectU32 ("tilegroup 128 rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    Ok = Ok && ExpectU32 ("tilegroup 128 count", Tg.TileCount, 128u);
    Ok = Ok && ExpectU32 ("tilegroup 128 last row", Tg.Tile[127].Row, 1u);
    Ok = Ok && ExpectU32 ("tilegroup 128 last col", Tg.Tile[127].Column, 63u);
    Ok = Ok && ExpectU32 ("tilegroup 128 last offset", (uint32_t)Tg.Tile[127].Offset, 256u);
    Ok = Ok && ExpectU32 ("tilegroup 128 total", (uint32_t)TgN, 257u);
    Expect ("av1-tilegroup-128", Ok);
  }

  /* 拒绝：context_update_tile_id 越界（非均匀 3 列，2 位下标，tile 数 3）。 */
  {
    Av1SeqBase (&Seq);
    memset (&Refs, 0, sizeof (Refs));
    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_KEY;
    S.ShowFrame = 1u;
    S.OrderHint = 1u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    memset (&T, 0, sizeof (T));
    T.UniformTileSpacing = 0u;
    T.WidthInSbsMinus1[0] = 1u;
    T.WidthInSbsMinus1[1] = 1u;
    T.WidthInSbsMinus1[2] = 1u;
    T.HeightInSbsMinus1[0] = 4u;
    T.ContextUpdateTileId = 3u;
    T.TileSizeBytesMinus1 = 0u;
    N = Av1FrameTailBuild (Buf, sizeof (Buf), &Seq, &Fh, &Refs, &T);
    Rc = VpaFrameHeaderParseRest (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("tilegroup reject ctx rc", (uint32_t)Rc, (uint32_t)VPA_ERR_CONFORM);
    Ok = Ok && ExpectAv1Str ("tilegroup reject ctx field", Fh.Err.Field,
                             "context_update_tile_id");
    Ok = Ok && ExpectU32 ("tilegroup reject ctx value", Fh.Err.Value, 3u);
    Expect ("av1-tilegroup-reject-context", Ok);
  }

  /* 拒绝：tile 总数超过 128（4096×2304、64 列 × 64 行）。 */
  {
    static const AV1_SEQ_SPEC k_tall = { 0u, 8u, 0u, 0u, 0u, 0u, 4096u, 2304u, 0u };
    uint8_t SeqBuf[256];
    size_t SeqN = Av1SeqBuild (SeqBuf, sizeof (SeqBuf), &k_tall);

    (void)VpaSeqHeaderParse (SeqBuf, SeqN, &Seq);
    memset (&Refs, 0, sizeof (Refs));
    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_KEY;
    S.ShowFrame = 1u;
    S.OrderHint = 1u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    memset (&T, 0, sizeof (T));
    T.UniformTileSpacing = 1u;
    T.TileColsLog2 = 6u;
    T.TileRowsLog2 = 6u;
    T.ContextUpdateTileId = 0u;
    T.TileSizeBytesMinus1 = 0u;
    N = Av1FrameTailBuild (Buf, sizeof (Buf), &Seq, &Fh, &Refs, &T);
    Rc = VpaFrameHeaderParseRest (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("tilegroup reject num rc", (uint32_t)Rc, (uint32_t)VPA_ERR_CONFORM);
    Ok = Ok && ExpectAv1Str ("tilegroup reject num field", Fh.Err.Field, "NumTiles");
    Ok = Ok && ExpectU32 ("tilegroup reject num value", Fh.Err.Value, 2304u);
    Expect ("av1-tilegroup-reject-num", Ok);
  }

  /* 拒绝：tile 长度字段被截断（2 字节长度，载荷只剩 1 字节）。 */
  {
    Av1SeqBase (&Seq);
    memset (&Refs, 0, sizeof (Refs));
    memset (&S, 0, sizeof (S));
    S.FrameType = VPA_FRAME_TYPE_KEY;
    S.ShowFrame = 1u;
    S.OrderHint = 1u;
    N = Av1FrameBuild (Buf, sizeof (Buf), &Seq, &S);
    Rc = VpaFrameHeaderParse (Buf, N, &Seq, &Refs, &Fh);
    memset (&T, 0, sizeof (T));
    T.UniformTileSpacing = 1u;
    T.TileColsLog2 = 1u;
    T.TileRowsLog2 = 1u;
    T.TileSizeBytesMinus1 = 1u;
    N = Av1FrameTailBuild (Buf, sizeof (Buf), &Seq, &Fh, &Refs, &T);
    Rc = VpaFrameHeaderParseRest (Buf, N, &Seq, &Refs, &Fh);
    Ok = ExpectU32 ("tilegroup trunc size head rc", (uint32_t)Rc, (uint32_t)VPA_OK);
    memset (TgBuf, 0, 4u);
    Rc = VpaTileGroupParse (TgBuf, 2u, &Fh.Tile, 0u, &Tg);
    Ok = Ok && ExpectU32 ("tilegroup trunc size rc", (uint32_t)Rc, (uint32_t)VPA_ERR_TRUNC);
    Ok = Ok && ExpectAv1Str ("tilegroup trunc size field", Tg.Err.Field,
                             "tile_size_minus_1");
    Expect ("av1-tilegroup-trunc-size", Ok);
  }
}

/* ---- 组入口 -------------------------------------------------------------------------------------------------- */

/* 本组用例，按拆分前 main 的调用次序；由 vdecprobe_test.c 的 main 调用。 */
void
VdtRunAv1Hdr (void)
{
  TestAv1SequenceHeader ();
  TestAv1FrameHeader ();
  TestAv1FrameTail ();
  TestAv1TileGroup ();
}
