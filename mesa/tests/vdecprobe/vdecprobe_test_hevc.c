/*
 * gpu-win/mesa/tests/vdecprobe/vdecprobe_test_hevc.c：HEVC 组：参数集的位写入与拼装、片头/POC/参考集/表面/DXVA 与真实向量
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 从 vdecprobe_test.c 原样搬出（只做去 static、原型进 vdecprobe_test_priv.h、调整包含）。组入口 VdtRunHevc 按拆分前
 * main 的次序调用本组用例，由 vdecprobe_test.c 的 main 调用。
 *
 * HEVC 的用例（vdecprobe_hevc.h）覆盖两个部分。第一部分是 Annex B 拆 NAL（跳过 VPS 找
 * SPS 与 PPS）、320x240 Main 与 Main10 的 SPS（含两组短期参考集、32 个长期参考、混用
 * 缺省/预测/显式的缩放表、带 HRD 的 VUI）、单测里的尺寸与色度取样边界、64 组短期
 * 参考集的连续预测、tile 的 PPS（均匀、非均匀的上限、缩放表）与各条拒绝，并核对 4x4、
 * 8x8 的上右对角扫描次序与缺省缩放表。第二部分是手拼的 IDR、P、B 序列的片头（显式、显式
 * 且预测、用 SPS 下标、两种长期参考、依赖片段、num_extra_slice_header_bits 与
 * output_flag_present_flag）、POC（8.3.1 的回绕、负值与溢出）、参考集与 DPB（8.3.2 的
 * 三个集合、同一 POC 低位的两个长期参考、参考缺失）、表面分配（17 个号的池），同一 DPB
 * 连续走 IDR、P、B 的逐帧核对，片头的防竞争字节，以及三种 DXVA 结构的逐字段填写与 SDK
 * 边界取值、片表夹带参数集时的拒绝。
 */
#include "vdecprobe_test_priv.h"
#include "vdecprobe_hevc_vectors.h"
/* ---- HEVC：参数集的位写入与拼装 ---------------------------------------------------------------------------------- */

/*
 * HEVC 的 NAL 头是两字节（H.264 是一字节），其余沿用 VPG_WRITER：起始码、防竞争字节与
 * rbsp_trailing_bits 的写法相同。Type 是 nal_unit_type，Layer 是 nuh_layer_id，Tid 是
 * nuh_temporal_id_plus1。
 */
void
HtBeginNal (VPG_WRITER *W, uint32_t Type, uint32_t Layer, uint32_t Tid)
{
  W->Escape = 0;
  VpgStore (W, 0);
  VpgStore (W, 0);
  VpgStore (W, 0);
  VpgStore (W, 1);
  VpgStore (W, (uint8_t)((Type << 1) | ((Layer >> 5) & 1u)));
  VpgStore (W, (uint8_t)(((Layer & 0x1Fu) << 3) | (Tid & 7u)));
  W->Escape  = 1;
  W->ZeroRun = 0;
}

/*
 * SPS 的公共段，游标停在 scaling_list_enabled_flag 之前：MaxSubLayersMinus1 为 0、
 * general 层按 Main tier 写、CTB 64（最小 CB 8）、最大变换块 32、变换层级不限。
 */
void
HtSpsBody (VPG_WRITER *W, const HT_SPS_HEAD *P)
{
  VpgPutBits (W, 0u, 4);   /* sps_video_parameter_set_id */
  VpgPutBits (W, 0u, 3);   /* sps_max_sub_layers_minus1 */
  VpgPutBits (W, 1u, 1);   /* sps_temporal_id_nesting_flag */
  VpgPutBits (W, 0u, 2);   /* general_profile_space */
  VpgPutBits (W, 0u, 1);   /* general_tier_flag：Main tier */
  VpgPutBits (W, P->ProfileIdc, 5);
  VpgPutBits (W, 0u, 32);  /* general_profile_compatibility_flag */
  VpgPutBits (W, 0u, 4);   /* 四个 source/constraint 标志 */
  VpgPutBits (W, 0u, 32);  /* 约束段前 32 位 */
  VpgPutBits (W, 0u, 11);  /* 约束段后 11 位 */
  VpgPutBits (W, 0u, 1);   /* general_inbld_flag */
  VpgPutBits (W, P->LevelIdc, 8);
  VpgPutUe (W, 0u);        /* sps_seq_parameter_set_id */
  VpgPutUe (W, P->ChromaFormatIdc);
  if (P->ChromaFormatIdc == 3u) {
    VpgPutBits (W, P->SeparateColourPlaneFlag, 1);
  }
  VpgPutUe (W, P->Width);
  VpgPutUe (W, P->Height);
  VpgPutBits (W, 0u, 1);   /* conformance_window_flag */
  VpgPutUe (W, P->BitDepthLumaMinus8);
  VpgPutUe (W, P->BitDepthChromaMinus8);
  VpgPutUe (W, P->Log2MaxPocLsbMinus4);
  VpgPutBits (W, 0u, 1);   /* sps_sub_layer_ordering_info_present_flag：只有最高层 */
  VpgPutUe (W, 4u);        /* sps_max_dec_pic_buffering_minus1 */
  VpgPutUe (W, 0u);        /* sps_max_num_reorder_pics */
  VpgPutUe (W, 0u);        /* sps_max_latency_increase_plus1 */
  VpgPutUe (W, 0u);        /* log2_min_luma_coding_block_size_minus3：最小 CB 8 */
  VpgPutUe (W, 3u);        /* log2_diff_max_min_luma_coding_block_size：CTB 64 */
  VpgPutUe (W, 0u);        /* log2_min_luma_transform_block_size_minus2：4 */
  VpgPutUe (W, 3u);        /* log2_diff_max_min_luma_transform_block_size：32 */
  VpgPutUe (W, 0u);        /* max_transform_hierarchy_depth_inter */
  VpgPutUe (W, 0u);        /* max_transform_hierarchy_depth_intra */
}

/* SPS 的尾段：没有缩放表、PCM、参考集、VUI 与扩展，写到 rbsp_trailing_bits。 */
void
HtSpsPlainTail (VPG_WRITER *W)
{
  VpgPutBits (W, 0u, 1);   /* scaling_list_enabled_flag */
  VpgPutBits (W, 0u, 1);   /* amp_enabled_flag */
  VpgPutBits (W, 0u, 1);   /* sample_adaptive_offset_enabled_flag */
  VpgPutBits (W, 0u, 1);   /* pcm_enabled_flag */
  VpgPutUe (W, 0u);        /* num_short_term_ref_pic_sets */
  VpgPutBits (W, 0u, 1);   /* long_term_ref_pics_present_flag */
  VpgPutBits (W, 0u, 1);   /* sps_temporal_mvp_enabled_flag */
  VpgPutBits (W, 0u, 1);   /* strong_intra_smoothing_enabled_flag */
  VpgPutBits (W, 0u, 1);   /* vui_parameters_present_flag */
  VpgPutBits (W, 0u, 1);   /* sps_extension_present_flag */
  VpgTrailingBits (W);
}

/*
 * SPS 的尾段：没有缩放表、PCM、参考集与 VUI，扩展存在标志为 1，四个扩展标志与 4 位
 * 保留位由调用方给。
 */
static void
HtSpsTailExt (VPG_WRITER *W, uint32_t RangeFlag, uint32_t MultilayerFlag, uint32_t ThreeDFlag,
              uint32_t SccFlag, uint32_t Extension4Bits)
{
  VpgPutBits (W, 0u, 1);   /* scaling_list_enabled_flag */
  VpgPutBits (W, 0u, 1);   /* amp_enabled_flag */
  VpgPutBits (W, 0u, 1);   /* sample_adaptive_offset_enabled_flag */
  VpgPutBits (W, 0u, 1);   /* pcm_enabled_flag */
  VpgPutUe (W, 0u);        /* num_short_term_ref_pic_sets */
  VpgPutBits (W, 0u, 1);   /* long_term_ref_pics_present_flag */
  VpgPutBits (W, 0u, 1);   /* sps_temporal_mvp_enabled_flag */
  VpgPutBits (W, 0u, 1);   /* strong_intra_smoothing_enabled_flag */
  VpgPutBits (W, 0u, 1);   /* vui_parameters_present_flag */
  VpgPutBits (W, 1u, 1);   /* sps_extension_present_flag */
  VpgPutBits (W, RangeFlag, 1);
  VpgPutBits (W, MultilayerFlag, 1);
  VpgPutBits (W, ThreeDFlag, 1);
  VpgPutBits (W, SccFlag, 1);
  VpgPutBits (W, Extension4Bits, 4);
  VpgTrailingBits (W);
}

/* 显式写一张缩放表：pred_mode 为 1，sizeId > 1 时先写 DC，再写 CoefNum 个 delta；
   只有第一个 delta 由 FirstDelta 给，其余为 0（delta 逐个累加，整张表因此是同一个值）。 */
static void
HtScalingExplicit (VPG_WRITER *W, uint32_t SizeId, int32_t DcMinus8, int32_t FirstDelta,
                   uint32_t CoefNum)
{
  uint32_t I;

  VpgPutBits (W, 1u, 1);   /* scaling_list_pred_mode_flag */
  if (SizeId > 1u) {
    VpgPutSe (W, DcMinus8);
  }
  VpgPutSe (W, FirstDelta);
  for (I = 1u; I < CoefNum; I++) {
    VpgPutSe (W, 0);
  }
}

/* 预测写：pred_mode 为 0，引用前 Delta 张表（Delta 为 0 时用缺省表）。 */
static void
HtScalingPred (VPG_WRITER *W, uint32_t Delta)
{
  VpgPutBits (W, 0u, 1);
  VpgPutUe (W, Delta);
}

/*
 * 混用缺省、预测与显式三种写法的 scaling_list_data()：4x4 的 0、3 显式，1、4 预测前一张，
 * 2、5 缺省；8x8 的 0、5 缺省（5 是 inter），1 预测、2、3 显式、4 预测；16x16 的 0、4
 * 显式（DC 为 10 与 8），1、5 预测、2 缺省、3 预测 2；32x32 的 0 缺省、3 显式（DC 为 9）。
 */
static void
HtScalingDataMixed (VPG_WRITER *W)
{
  HtScalingExplicit (W, 0u, 0, 0, 16u);
  HtScalingPred (W, 1u);
  HtScalingPred (W, 0u);
  HtScalingExplicit (W, 0u, 0, 7, 16u);
  HtScalingPred (W, 1u);
  HtScalingPred (W, 0u);
  HtScalingPred (W, 0u);
  HtScalingPred (W, 1u);
  HtScalingExplicit (W, 1u, 0, 2, 64u);
  HtScalingExplicit (W, 1u, 0, 0, 64u);
  HtScalingPred (W, 3u);
  HtScalingPred (W, 0u);
  HtScalingExplicit (W, 2u, 2, 0, 64u);
  HtScalingPred (W, 1u);
  HtScalingPred (W, 0u);
  HtScalingPred (W, 1u);
  HtScalingExplicit (W, 2u, 0, 0, 64u);
  HtScalingPred (W, 1u);
  HtScalingPred (W, 0u);
  HtScalingExplicit (W, 3u, 1, 0, 64u);
}

/*
 * 附录 E.2.1 的 VUI：各段都开，timing 里带 HRD（nal 与 vcl 两组、sub_pic 开、cpb_cnt 为 1，
 * 每组各两项），最后是 bitstream restriction 的五个 ue(v)。只为让 SPS 的“跳过 VUI”
 * 走过每个分支。
 */
static void
HtWriteVuiFull (VPG_WRITER *W)
{
  uint32_t I;
  uint32_t J;

  VpgPutBits (W, 1u, 1);   /* aspect_ratio_info_present_flag */
  VpgPutBits (W, 255u, 8); /* aspect_ratio_idc = EXTENDED_SAR */
  VpgPutBits (W, 1u, 16);  /* sar_width */
  VpgPutBits (W, 1u, 16);  /* sar_height */
  VpgPutBits (W, 1u, 1);   /* overscan_info_present_flag */
  VpgPutBits (W, 0u, 1);   /* overscan_appropriate_flag */
  VpgPutBits (W, 1u, 1);   /* video_signal_type_present_flag */
  VpgPutBits (W, 5u, 3);   /* video_format */
  VpgPutBits (W, 0u, 1);   /* video_full_range_flag */
  VpgPutBits (W, 1u, 1);   /* colour_description_present_flag */
  VpgPutBits (W, 1u, 8);   /* colour_primaries */
  VpgPutBits (W, 1u, 8);   /* transfer_characteristics */
  VpgPutBits (W, 1u, 8);   /* matrix_coeffs */
  VpgPutBits (W, 1u, 1);   /* chroma_loc_info_present_flag */
  VpgPutUe (W, 0u);        /* chroma_sample_loc_type_top_field */
  VpgPutUe (W, 0u);        /* chroma_sample_loc_type_bottom_field */
  VpgPutBits (W, 1u, 1);   /* neutral_chroma_indication_flag */
  VpgPutBits (W, 0u, 1);   /* field_seq_flag */
  VpgPutBits (W, 1u, 1);   /* frame_field_info_present_flag */
  VpgPutBits (W, 1u, 1);   /* default_display_window_flag */
  VpgPutUe (W, 0u);        /* def_disp_win_left_offset */
  VpgPutUe (W, 0u);        /* def_disp_win_right_offset */
  VpgPutUe (W, 0u);        /* def_disp_win_top_offset */
  VpgPutUe (W, 0u);        /* def_disp_win_bottom_offset */
  VpgPutBits (W, 1u, 1);   /* vui_timing_info_present_flag */
  VpgPutBits (W, 1u, 32);  /* vui_num_units_in_tick */
  VpgPutBits (W, 30u, 32); /* vui_time_scale */
  VpgPutBits (W, 1u, 1);   /* vui_poc_proportional_to_timing_flag */
  VpgPutUe (W, 0u);        /* vui_num_ticks_poc_diff_one_minus1 */
  VpgPutBits (W, 1u, 1);   /* vui_hrd_parameters_present_flag */
  VpgPutBits (W, 1u, 1);   /* nal_hrd_parameters_present_flag */
  VpgPutBits (W, 1u, 1);   /* vcl_hrd_parameters_present_flag */
  VpgPutBits (W, 1u, 1);   /* sub_pic_hrd_params_present_flag */
  VpgPutBits (W, 0u, 8);   /* tick_divisor_minus2 */
  VpgPutBits (W, 0u, 5);   /* du_cpb_removal_delay_increment_length_minus1 */
  VpgPutBits (W, 0u, 1);   /* sub_pic_cpb_params_in_pic_timing_sei_flag */
  VpgPutBits (W, 0u, 5);   /* dpb_output_delay_du_length_minus1 */
  VpgPutBits (W, 0u, 4);   /* bit_rate_scale */
  VpgPutBits (W, 0u, 4);   /* cpb_size_scale */
  VpgPutBits (W, 0u, 4);   /* cpb_size_du_scale */
  VpgPutBits (W, 0u, 5);   /* initial_cpb_removal_delay_length_minus1 */
  VpgPutBits (W, 0u, 5);   /* au_cpb_removal_delay_length_minus1 */
  VpgPutBits (W, 0u, 5);   /* dpb_output_delay_length_minus1 */
  VpgPutBits (W, 1u, 1);   /* fixed_pic_rate_general_flag[0] */
  VpgPutUe (W, 0u);        /* elemental_duration_in_tc_minus1[0] */
  VpgPutUe (W, 1u);        /* cpb_cnt_minus1[0]：两项 */
  for (I = 0u; I < 2u; I++) {
    for (J = 0u; J < 2u; J++) {
      VpgPutUe (W, 0u);    /* bit_rate_value_minus1 / (vcl 的) 同项 */
      VpgPutUe (W, 0u);    /* cpb_size_value_minus1 */
      VpgPutUe (W, 0u);    /* cpb_size_du_value_minus1 */
      VpgPutUe (W, 0u);    /* bit_rate_du_value_minus1 */
      VpgPutBits (W, 0u, 1);   /* cbr_flag */
    }
  }
  VpgPutBits (W, 1u, 1);   /* bitstream_restriction_flag */
  VpgPutBits (W, 1u, 1);   /* tiles_fixed_structure_flag */
  VpgPutBits (W, 1u, 1);   /* motion_vectors_over_pic_boundaries_flag */
  VpgPutBits (W, 1u, 1);   /* restricted_ref_pic_lists_flag */
  VpgPutUe (W, 0u);        /* min_spatial_segmentation_idc */
  VpgPutUe (W, 0u);        /* max_bytes_per_pic_denom */
  VpgPutUe (W, 0u);        /* max_bits_per_min_cu_denom */
  VpgPutUe (W, 0u);        /* log2_max_mv_length_horizontal */
  VpgPutUe (W, 0u);        /* log2_max_mv_length_vertical */
}

/* RPS 0：-1（用于本帧）、-3（不用于本帧）、+2（用于本帧）。 */
static void
HtStRpsDirect0 (VPG_WRITER *W)
{
  VpgPutUe (W, 2u);        /* num_negative_pics */
  VpgPutUe (W, 1u);        /* num_positive_pics */
  VpgPutUe (W, 0u);        /* delta_poc_s0_minus1：-1 */
  VpgPutBits (W, 1u, 1);   /* used_by_curr_pic_s0_flag */
  VpgPutUe (W, 1u);        /* delta_poc_s0_minus1：-3 */
  VpgPutBits (W, 0u, 1);
  VpgPutUe (W, 1u);        /* delta_poc_s1_minus1：+2 */
  VpgPutBits (W, 1u, 1);
}

/* RPS 1：从 RPS 0 预测，deltaRps = +1；j = 0..3 依次为 used / use_delta = 1/–、0/0、1/–、0/1。 */
static void
HtStRpsPredicted1 (VPG_WRITER *W)
{
  VpgPutBits (W, 1u, 1);   /* inter_ref_pic_set_prediction_flag */
  VpgPutBits (W, 0u, 1);   /* delta_rps_sign */
  VpgPutUe (W, 0u);        /* abs_delta_rps_minus1 */
  VpgPutBits (W, 1u, 1);   /* j = 0：used_by_curr_pic_flag */
  VpgPutBits (W, 0u, 1);   /* j = 1：used 0 */
  VpgPutBits (W, 0u, 1);   /* j = 1：use_delta 0 */
  VpgPutBits (W, 1u, 1);   /* j = 2：used 1 */
  VpgPutBits (W, 0u, 1);   /* j = 3：used 0 */
  VpgPutBits (W, 1u, 1);   /* j = 3：use_delta 1 */
}

/* 一个 PPS 的取值。Tiles 为 0 时不写 tile 的一组；ColsMinus1、RowsMinus1 只在 Tiles
   为 1 时用；PpsScaling 为 1 时写 HtScalingDataMixed。 */
typedef struct {
  int32_t  InitQp;
  int32_t  CbQp;
  int32_t  CrQp;
  uint32_t Tiles;
  uint32_t ColsMinus1;
  uint32_t RowsMinus1;
  uint32_t Uniform;
  uint32_t PpsScaling;
  uint32_t DeblockDisabled;
  int32_t  Beta;
  int32_t  Tc;
  uint32_t ExtensionRange;
  uint32_t ExtensionMultilayer;
  uint32_t ExtensionThreeD;
  uint32_t ExtensionScc;
} HT_PPS;

/* PPS 的数据部分（7.3.2.3.1），写到 pps_extension 的一组为止（含其中的标志）。 */
static void
HtPpsBody (VPG_WRITER *W, const HT_PPS *P)
{
  uint32_t I;

  VpgPutUe (W, 0u);        /* pps_pic_parameter_set_id */
  VpgPutUe (W, 0u);        /* pps_seq_parameter_set_id */
  VpgPutBits (W, 1u, 1);   /* dependent_slice_segments_enabled_flag */
  VpgPutBits (W, 0u, 1);   /* output_flag_present_flag */
  VpgPutBits (W, 7u, 3);   /* num_extra_slice_header_bits：三位的上限 */
  VpgPutBits (W, 1u, 1);   /* sign_data_hiding_enabled_flag */
  VpgPutBits (W, 1u, 1);   /* cabac_init_present_flag */
  VpgPutUe (W, 14u);       /* num_ref_idx_l0_default_active_minus1：上限 */
  VpgPutUe (W, 14u);       /* num_ref_idx_l1_default_active_minus1 */
  VpgPutSe (W, P->InitQp);
  VpgPutBits (W, 0u, 1);   /* constrained_intra_pred_flag */
  VpgPutBits (W, 1u, 1);   /* transform_skip_enabled_flag */
  VpgPutBits (W, 1u, 1);   /* cu_qp_delta_enabled_flag */
  VpgPutUe (W, 0u);        /* diff_cu_qp_delta_depth */
  VpgPutSe (W, P->CbQp);
  VpgPutSe (W, P->CrQp);
  VpgPutBits (W, 1u, 1);   /* pps_slice_chroma_qp_offsets_present_flag */
  VpgPutBits (W, 1u, 1);   /* weighted_pred_flag */
  VpgPutBits (W, 1u, 1);   /* weighted_bipred_flag */
  VpgPutBits (W, 0u, 1);   /* transquant_bypass_enabled_flag */
  VpgPutBits (W, P->Tiles, 1);
  VpgPutBits (W, 1u, 1);   /* entropy_coding_sync_enabled_flag：WPP 开 */
  if (P->Tiles != 0u) {
    VpgPutUe (W, P->ColsMinus1);
    VpgPutUe (W, P->RowsMinus1);
    VpgPutBits (W, P->Uniform, 1);
    if (P->Uniform == 0u) {
      for (I = 0u; I < P->ColsMinus1; I++) {
        VpgPutUe (W, 1u);  /* column_width_minus1：每列两个 CTB */
      }
      for (I = 0u; I < P->RowsMinus1; I++) {
        VpgPutUe (W, 1u);  /* row_height_minus1 */
      }
    }
    VpgPutBits (W, 0u, 1); /* loop_filter_across_tiles_enabled_flag */
  }
  VpgPutBits (W, 1u, 1);   /* pps_loop_filter_across_slices_enabled_flag */
  VpgPutBits (W, 1u, 1);   /* deblocking_filter_control_present_flag */
  VpgPutBits (W, 1u, 1);   /* deblocking_filter_override_enabled_flag */
  VpgPutBits (W, P->DeblockDisabled, 1);
  if (P->DeblockDisabled == 0u) {
    VpgPutSe (W, P->Beta);
    VpgPutSe (W, P->Tc);
  }
  VpgPutBits (W, P->PpsScaling, 1);
  if (P->PpsScaling != 0u) {
    HtScalingDataMixed (W);
  }
  VpgPutBits (W, 1u, 1);   /* lists_modification_present_flag */
  VpgPutUe (W, 0u);        /* log2_parallel_merge_level_minus2 */
  VpgPutBits (W, 0u, 1);   /* slice_segment_header_extension_present_flag */
  VpgPutBits (W, ((P->ExtensionRange != 0u) || (P->ExtensionMultilayer != 0u) ||
                 (P->ExtensionThreeD != 0u) || (P->ExtensionScc != 0u)) ? 1u : 0u, 1);
  if ((P->ExtensionRange != 0u) || (P->ExtensionMultilayer != 0u) ||
      (P->ExtensionThreeD != 0u) || (P->ExtensionScc != 0u)) {
    VpgPutBits (W, P->ExtensionRange, 1);
    VpgPutBits (W, P->ExtensionMultilayer, 1);
    VpgPutBits (W, P->ExtensionThreeD, 1);
    VpgPutBits (W, P->ExtensionScc, 1);
    VpgPutBits (W, 0u, 4);   /* pps_extension_4bits */
  }
}

/* 拒绝的字段名与取值。Err->Field 为 NULL 时按不符处理。 */
int
ExpectErr (const char *Name, const HPHE_ERR *Err, int Code, const char *Field, uint32_t Value)
{
  if (Err->Code != Code) {
    Why ("%s: code %d, expected %d", Name, Err->Code, Code);
    return 0;
  }
  if ((Err->Field == NULL) || (strcmp (Err->Field, Field) != 0)) {
    Why ("%s: field %s, expected %s", Name, (Err->Field != NULL) ? Err->Field : "(none)", Field);
    return 0;
  }
  if (Err->Value != Value) {
    Why ("%s: value %u, expected %u", Name, (unsigned)Err->Value, (unsigned)Value);
    return 0;
  }
  return 1;
}

/*
 * NAL 切分、参数集查找（跳过 VPS）与两段参数集经 NAL 入口（去防竞争字节）的解析。
 * 顺带输入坏 NAL 头（forbidden_zero_bit 为 1）与没有起始码的缓冲，以及与 SPS 类型不符
 * 的 NAL。单测第 2 条的 SDK 边界值在这条里是 num_extra_slice_header_bits（PPS 里的
 * 三位上限 7）。
 */
static void
TestHevcNal (void)
{
  static uint8_t Buf[1024];
  static uint8_t Rbsp[1024];
  static const uint8_t k_bad_header[6] = { 0x00u, 0x00u, 0x00u, 0x01u, 0x80u, 0x01u };
  static const uint8_t k_no_start[4] = { 0x00u, 0x00u, 0x02u, 0x01u };
  VPG_WRITER  W;
  HT_SPS_HEAD Head;
  HT_PPS      Pp;
  HPHE_NAL    Nals[8];
  HPHE_SPS    Sps;
  HPHE_PPS    Pps;
  HPHE_ERR    Err;
  uint32_t    Count = 0u;
  uint32_t    SpsIndex = 0u;
  uint32_t    PpsIndex = 0u;
  int         Ok = 1;

  g_why[0] = '\0';
  memset (&Head, 0, sizeof (Head));
  Head.ProfileIdc = 2u;
  Head.LevelIdc = 120u;
  Head.ChromaFormatIdc = 1u;
  Head.BitDepthLumaMinus8 = 2u;
  Head.BitDepthChromaMinus8 = 2u;
  Head.Width = 320u;
  Head.Height = 240u;
  Head.Log2MaxPocLsbMinus4 = 6u;

  VpgInit (&W, Buf, sizeof (Buf));
  HtBeginNal (&W, 32u, 0u, 1u);   /* VPS：本探针跳过 */
  VpgPutBits (&W, 0u, 4);         /* vps_video_parameter_set_id */
  VpgTrailingBits (&W);
  HtBeginNal (&W, 33u, 0u, 1u);
  HtSpsBody (&W, &Head);
  HtSpsPlainTail (&W);
  VpgEndNal (&W);
  HtBeginNal (&W, 34u, 0u, 1u);
  memset (&Pp, 0, sizeof (Pp));
  Pp.InitQp = -26;
  Pp.CbQp = -12;
  Pp.CrQp = 12;
  Pp.Beta = -6;
  Pp.Tc = 6;
  HtPpsBody (&W, &Pp);
  VpgTrailingBits (&W);
  VpgEndNal (&W);

  Ok = Ok && ExpectU32 ("hevc-nal split",
                        (uint32_t)HpheSplitAnnexB (Buf, W.Len, Nals, 8u, &Count, &Err), 0u);
  Ok = Ok && ExpectU32 ("hevc-nal count", Count, 3u);
  Ok = Ok && ExpectU32 ("hevc-nal type 0", Nals[0].Type, HPHE_NAL_VPS);
  Ok = Ok && ExpectU32 ("hevc-nal type 1", Nals[1].Type, HPHE_NAL_SPS);
  Ok = Ok && ExpectU32 ("hevc-nal type 2", Nals[2].Type, HPHE_NAL_PPS);
  Ok = Ok && ExpectU32 ("hevc-nal layer", Nals[1].Layer, 0u);
  Ok = Ok && ExpectU32 ("hevc-nal tid", Nals[1].Tid, 1u);
  Ok = Ok && ExpectU32 ("hevc-nal first start", Nals[0].StartCode, 0u);
  Ok = Ok && ExpectU32 ("hevc-nal first header", Nals[0].Header, 4u);
  Ok = Ok && ExpectU32 ("hevc-nal first payload", Nals[0].Payload, 6u);
  Ok = Ok && ExpectU32 ("hevc-nal contiguous", Nals[1].StartCode, Nals[0].End);
  Ok = Ok && ExpectU32 ("hevc-nal last end", Nals[2].End, W.Len);
  Ok = Ok && ExpectU32 ("hevc-nal payload before end",
                        (Nals[1].Payload < Nals[1].End) ? 1u : 0u, 1u);
  /* VPS 跳过：第一段 SPS 与第一段 PPS 的下标是 1 与 2。 */
  Ok = Ok && ExpectU32 ("hevc-nal find param sets",
                        (uint32_t)HpheFindParamSet (Nals, Count, &SpsIndex, &PpsIndex), 1u);
  Ok = Ok && ExpectU32 ("hevc-nal sps index", SpsIndex, 1u);
  Ok = Ok && ExpectU32 ("hevc-nal pps index", PpsIndex, 2u);
  /* 经 NAL 入口解析：去防竞争字节后与上面的 SPS/PPS 相同。 */
  Ok = Ok && ExpectU32 ("hevc-nal sps parse",
                        (uint32_t)HpheParseSpsNal (Buf + Nals[1].Header,
                                                  Nals[1].End - Nals[1].Header,
                                                  Rbsp, sizeof (Rbsp), &Sps, &Err), 0u);
  Ok = Ok && ExpectU32 ("hevc-nal sps width", Sps.Width, 320u);
  Ok = Ok && ExpectU32 ("hevc-nal sps bit depth", Sps.BitDepthLumaMinus8, 2u);
  Ok = Ok && ExpectU32 ("hevc-nal pps parse",
                        (uint32_t)HpheParsePpsNal (Buf + Nals[2].Header,
                                                  Nals[2].End - Nals[2].Header,
                                                  Rbsp, sizeof (Rbsp), &Pps, &Err), 0u);
  Ok = Ok && ExpectI32 ("hevc-nal pps init qp", Pps.InitQpMinus26, -26);
  Ok = Ok && ExpectU32 ("hevc-nal pps extra bits", Pps.NumExtraSliceHeaderBits, 7u);
  Ok = Ok && ExpectU32 ("hevc-nal pps tiles", Pps.TilesEnabled, 0u);
  /* 三字节起始码：第一段用 00 00 01，第二段用 00 00 00 01。 */
  {
    static const uint8_t k_three[12] = {
      0x00u, 0x00u, 0x01u, 0x42u, 0x01u, 0xA5u,
      0x00u, 0x00u, 0x00u, 0x01u, 0x44u, 0x01u,
    };

    Ok = Ok && ExpectU32 ("hevc-nal 3-byte start",
                          (uint32_t)HpheSplitAnnexB (k_three, sizeof (k_three), Nals, 8u,
                                                     &Count, &Err), 0u);
    Ok = Ok && ExpectU32 ("hevc-nal 3-byte count", Count, 2u);
    Ok = Ok && ExpectU32 ("hevc-nal 3-byte type 0", Nals[0].Type, HPHE_NAL_SPS);
    Ok = Ok && ExpectU32 ("hevc-nal 3-byte type 1", Nals[1].Type, HPHE_NAL_PPS);
    Ok = Ok && ExpectU32 ("hevc-nal 3-byte start offset", Nals[0].StartCode, 0u);
    Ok = Ok && ExpectU32 ("hevc-nal 3-byte header", Nals[0].Header, 3u);
    Ok = Ok && ExpectU32 ("hevc-nal 3-byte payload", Nals[0].Payload, 5u);
    Ok = Ok && ExpectU32 ("hevc-nal 3-byte end", Nals[0].End, 6u);
    Ok = Ok && ExpectU32 ("hevc-nal 4-byte start offset", Nals[1].StartCode, 6u);
    Ok = Ok && ExpectU32 ("hevc-nal last end covers input", Nals[1].End,
                          (uint32_t)sizeof (k_three));
  }
  /* 有三个 NAL、Cap 只有 2：容量不够。 */
  Ok = Ok && ExpectU32 ("hevc-nal capacity",
                        (uint32_t)HpheSplitAnnexB (Buf, W.Len, Nals, 2u, &Count, &Err),
                        (uint32_t)HPHE_ERR_SMALL);
  Ok = Ok && ExpectErr ("hevc-nal capacity reason",
                        &Err, HPHE_ERR_SMALL, "nal count", 3u);
  /* forbidden_zero_bit 为 1。 */
  Ok = Ok && ExpectU32 ("hevc-nal forbidden bit",
                        (uint32_t)HpheSplitAnnexB (k_bad_header, sizeof (k_bad_header),
                                                   Nals, 8u, &Count, &Err),
                        (uint32_t)HPHE_ERR_SYNTAX);
  Ok = Ok && ExpectErr ("hevc-nal forbidden reason",
                        &Err, HPHE_ERR_SYNTAX, "forbidden_zero_bit", 1u);
  /* 没有起始码。 */
  Ok = Ok && ExpectU32 ("hevc-nal no start code",
                        (uint32_t)HpheSplitAnnexB (k_no_start, sizeof (k_no_start),
                                                   Nals, 8u, &Count, &Err),
                        (uint32_t)HPHE_ERR_SYNTAX);
  Ok = Ok && ExpectErr ("hevc-nal no start reason",
                        &Err, HPHE_ERR_SYNTAX, "start code", k_no_start[0]);

  /* 上面最后一次 PPS 入口的解析把 Err 清了，这里重新给 SPS 的 NAL 让“类型不符”成立。 */
  Ok = Ok && ExpectU32 ("hevc-nal sps as pps",
                        (uint32_t)HpheParsePpsNal (Buf + Nals[1].Header,
                                                   Nals[1].End - Nals[1].Header,
                                                   Rbsp, sizeof (Rbsp), &Pps, &Err),
                        (uint32_t)HPHE_ERR_SYNTAX);
  Ok = Ok && ExpectErr ("hevc-nal sps as pps reason",
                        &Err, HPHE_ERR_SYNTAX, "nal_unit_type", HPHE_NAL_SPS);
  Expect ("hevc-nal", Ok);
}

/*
 * 320x240 Main SPS：两组短期参考集（第二组从第一组预测，deltaRps = +1）、32 个长期参考
 * （上限）、混用缺省、预测与显式的缩放表、PCM 开、VUI 开（含两段 HRD 与 bitstream
 * restriction）。断言解出的字段、两个集合的推导与缩放表逐项。
 */
static void
TestHevcSpsMain (void)
{
  static uint8_t Buf[4096];
  static uint8_t Rbsp[4096];
  HT_SPS_HEAD Head;
  HPHE_SPS   Sps;
  HPHE_ERR   Err;
  VPG_WRITER W;
  uint32_t   I;
  int        Ok = 1;

  g_why[0] = '\0';
  memset (&Head, 0, sizeof (Head));
  Head.ProfileIdc = 1u;          /* Main */
  Head.LevelIdc = 93u;           /* Level 3.1 */
  Head.ChromaFormatIdc = 1u;
  Head.BitDepthLumaMinus8 = 0u;
  Head.BitDepthChromaMinus8 = 0u;
  Head.Width = 320u;
  Head.Height = 240u;
  Head.Log2MaxPocLsbMinus4 = 4u; /* POC 8 位 */

  VpgInit (&W, Buf, sizeof (Buf));
  HtBeginNal (&W, 33u, 0u, 1u);
  HtSpsBody (&W, &Head);
  VpgPutBits (&W, 1u, 1);   /* scaling_list_enabled_flag */
  VpgPutBits (&W, 1u, 1);   /* sps_scaling_list_data_present_flag */
  HtScalingDataMixed (&W);
  VpgPutBits (&W, 1u, 1);   /* amp_enabled_flag */
  VpgPutBits (&W, 1u, 1);   /* sample_adaptive_offset_enabled_flag */
  VpgPutBits (&W, 1u, 1);   /* pcm_enabled_flag */
  VpgPutBits (&W, 7u, 4);   /* pcm_sample_bit_depth_luma_minus1：8 位 */
  VpgPutBits (&W, 7u, 4);   /* pcm_sample_bit_depth_chroma_minus1 */
  VpgPutUe (&W, 0u);        /* log2_min_pcm_luma_coding_block_size_minus3 */
  VpgPutUe (&W, 0u);        /* log2_diff_max_min_pcm_luma_coding_block_size */
  VpgPutBits (&W, 1u, 1);   /* pcm_loop_filter_disabled_flag */
  VpgPutUe (&W, 2u);        /* num_short_term_ref_pic_sets */
  HtStRpsDirect0 (&W);
  HtStRpsPredicted1 (&W);
  VpgPutBits (&W, 1u, 1);   /* long_term_ref_pics_present_flag */
  VpgPutUe (&W, 32u);       /* num_long_term_ref_pics_sps：上限 */
  for (I = 0u; I < 32u; I++) {
    VpgPutBits (&W, (I * 7u) & 0xFFu, 8);   /* lt_ref_pic_poc_lsb_sps，POC 8 位 */
    VpgPutBits (&W, I & 1u, 1);              /* used_by_curr_pic_lt_sps_flag */
  }
  VpgPutBits (&W, 1u, 1);   /* sps_temporal_mvp_enabled_flag */
  VpgPutBits (&W, 1u, 1);   /* strong_intra_smoothing_enabled_flag */
  VpgPutBits (&W, 1u, 1);   /* vui_parameters_present_flag */
  HtWriteVuiFull (&W);
  VpgPutBits (&W, 1u, 1);   /* sps_extension_present_flag */
  VpgPutBits (&W, 0u, 4);   /* 四个扩展标志全 0 */
  VpgPutBits (&W, 5u, 4);   /* sps_extension_4bits：保留位 */
  VpgTrailingBits (&W);
  VpgEndNal (&W);

  Ok = Ok && ExpectU32 ("hevc-sps parse",
                        (uint32_t)HpheParseSpsNal (Buf + 4u, W.Len - 4u, Rbsp, sizeof (Rbsp),
                                                  &Sps, &Err), 0u);
  Ok = Ok && ExpectU32 ("hevc-sps profile", Sps.ProfileIdc, 1u);
  Ok = Ok && ExpectU32 ("hevc-sps tier", Sps.TierFlag, 0u);
  Ok = Ok && ExpectU32 ("hevc-sps level", Sps.LevelIdc, 93u);
  Ok = Ok && ExpectU32 ("hevc-sps id", Sps.SpsId, 0u);
  Ok = Ok && ExpectU32 ("hevc-sps chroma", Sps.ChromaFormatIdc, 1u);
  Ok = Ok && ExpectU32 ("hevc-sps width", Sps.Width, 320u);
  Ok = Ok && ExpectU32 ("hevc-sps height", Sps.Height, 240u);
  Ok = Ok && ExpectU32 ("hevc-sps luma depth", Sps.BitDepthLumaMinus8, 0u);
  Ok = Ok && ExpectU32 ("hevc-sps chroma depth", Sps.BitDepthChromaMinus8, 0u);
  Ok = Ok && ExpectU32 ("hevc-sps poc bits", Sps.Log2MaxPocLsbMinus4, 4u);
  Ok = Ok && ExpectU32 ("hevc-sps dpb", Sps.MaxDecPicBufferingMinus1, 4u);
  Ok = Ok && ExpectU32 ("hevc-sps min cb", Sps.Log2MinLumaCbSizeMinus3, 0u);
  Ok = Ok && ExpectU32 ("hevc-sps ctb", Sps.Log2DiffMaxMinLumaCbSize, 3u);
  Ok = Ok && ExpectU32 ("hevc-sps min tb", Sps.Log2MinLumaTbSizeMinus2, 0u);
  Ok = Ok && ExpectU32 ("hevc-sps max tb", Sps.Log2DiffMaxMinLumaTbSize, 3u);
  Ok = Ok && ExpectU32 ("hevc-sps scaling enabled", Sps.ScalingListEnabled, 1u);
  Ok = Ok && ExpectU32 ("hevc-sps scaling present", Sps.SpsScalingListPresent, 1u);
  Ok = Ok && ExpectU32 ("hevc-sps amp", Sps.AmpEnabled, 1u);
  Ok = Ok && ExpectU32 ("hevc-sps sao", Sps.SaoEnabled, 1u);
  Ok = Ok && ExpectU32 ("hevc-sps pcm", Sps.PcmEnabled, 1u);
  Ok = Ok && ExpectU32 ("hevc-sps pcm luma depth", Sps.PcmBitDepthLumaMinus1, 7u);
  Ok = Ok && ExpectU32 ("hevc-sps pcm chroma depth", Sps.PcmBitDepthChromaMinus1, 7u);
  Ok = Ok && ExpectU32 ("hevc-sps pcm loop filter", Sps.PcmLoopFilterDisabled, 1u);
  Ok = Ok && ExpectU32 ("hevc-sps short rps count", Sps.NumShortTermRps, 2u);
  /* RPS 0 直接写出：-1（用）、-3（不用）、+2（用）。 */
  Ok = Ok && ExpectU32 ("hevc-sps rps0 negative", Sps.Rps[0].NumNegative, 2u);
  Ok = Ok && ExpectI32 ("hevc-sps rps0 s0 0", Sps.Rps[0].DeltaPocS0[0], -1);
  Ok = Ok && ExpectI32 ("hevc-sps rps0 s0 1", Sps.Rps[0].DeltaPocS0[1], -3);
  Ok = Ok && ExpectU32 ("hevc-sps rps0 used 0", Sps.Rps[0].UsedS0[0], 1u);
  Ok = Ok && ExpectU32 ("hevc-sps rps0 used 1", Sps.Rps[0].UsedS0[1], 0u);
  Ok = Ok && ExpectU32 ("hevc-sps rps0 positive", Sps.Rps[0].NumPositive, 1u);
  Ok = Ok && ExpectI32 ("hevc-sps rps0 s1 0", Sps.Rps[0].DeltaPocS1[0], 2);
  Ok = Ok && ExpectU32 ("hevc-sps rps0 s1 used", Sps.Rps[0].UsedS1[0], 1u);
  /* RPS 1 从 RPS 0 预测（deltaRps = +1）：+1（不用）与 +3（用）。 */
  Ok = Ok && ExpectU32 ("hevc-sps rps1 negative", Sps.Rps[1].NumNegative, 0u);
  Ok = Ok && ExpectU32 ("hevc-sps rps1 positive", Sps.Rps[1].NumPositive, 2u);
  Ok = Ok && ExpectI32 ("hevc-sps rps1 s1 0", Sps.Rps[1].DeltaPocS1[0], 1);
  Ok = Ok && ExpectU32 ("hevc-sps rps1 used 0", Sps.Rps[1].UsedS1[0], 0u);
  Ok = Ok && ExpectI32 ("hevc-sps rps1 s1 1", Sps.Rps[1].DeltaPocS1[1], 3);
  Ok = Ok && ExpectU32 ("hevc-sps rps1 used 1", Sps.Rps[1].UsedS1[1], 1u);
  Ok = Ok && ExpectU32 ("hevc-sps long term present", Sps.LongTermPicsPresent, 1u);
  Ok = Ok && ExpectU32 ("hevc-sps long term count", Sps.NumLongTermSps, 32u);
  Ok = Ok && ExpectU32 ("hevc-sps long term poc 31", Sps.LtPocLsbSps[31], 217u);
  Ok = Ok && ExpectU32 ("hevc-sps long term used 31", Sps.LtUsedSps[31], 1u);
  Ok = Ok && ExpectU32 ("hevc-sps temporal mvp", Sps.TemporalMvpEnabled, 1u);
  Ok = Ok && ExpectU32 ("hevc-sps strong intra", Sps.StrongIntraSmoothing, 1u);
  Ok = Ok && ExpectU32 ("hevc-sps vui", Sps.VuiPresent, 1u);
  Ok = Ok && ExpectU32 ("hevc-sps extension", Sps.ExtensionPresent, 1u);
  Ok = Ok && ExpectU32 ("hevc-sps range flag", Sps.RangeExtensionFlag, 0u);
  Ok = Ok && ExpectU32 ("hevc-sps extension 4bits", Sps.Extension4Bits, 5u);
  /* 缩放表：显式的整张是同一个值，预测照前一张拷，缺省取表 7-5、7-6。 */
  Ok = Ok && ExpectU32 ("hevc-sps scl 4x4 0", Sps.SpsScaling.List4x4[0][0], 8u);
  Ok = Ok && ExpectU32 ("hevc-sps scl 4x4 1", Sps.SpsScaling.List4x4[1][15], 8u);
  Ok = Ok && ExpectU32 ("hevc-sps scl 4x4 2", Sps.SpsScaling.List4x4[2][0], 16u);
  Ok = Ok && ExpectU32 ("hevc-sps scl 4x4 3", Sps.SpsScaling.List4x4[3][0], 15u);
  Ok = Ok && ExpectU32 ("hevc-sps scl 4x4 4", Sps.SpsScaling.List4x4[4][7], 15u);
  Ok = Ok && ExpectU32 ("hevc-sps scl 4x4 5", Sps.SpsScaling.List4x4[5][15], 16u);
  Ok = Ok && ExpectU32 ("hevc-sps scl 8x8 0", Sps.SpsScaling.List8x8[0][0], 16u);
  Ok = Ok && ExpectU32 ("hevc-sps scl 8x8 2", Sps.SpsScaling.List8x8[2][9], 10u);
  Ok = Ok && ExpectU32 ("hevc-sps scl 8x8 3", Sps.SpsScaling.List8x8[3][63], 8u);
  Ok = Ok && ExpectU32 ("hevc-sps scl 8x8 4", Sps.SpsScaling.List8x8[4][0], 16u);
  Ok = Ok && ExpectU32 ("hevc-sps scl 8x8 5", Sps.SpsScaling.List8x8[5][63], 91u);
  Ok = Ok && ExpectU32 ("hevc-sps scl 16x16 dc 0", Sps.SpsScaling.Dc16x16[0], 10u);
  Ok = Ok && ExpectU32 ("hevc-sps scl 16x16 0", Sps.SpsScaling.List16x16[0][63], 10u);
  Ok = Ok && ExpectU32 ("hevc-sps scl 16x16 dc 1", Sps.SpsScaling.Dc16x16[1], 10u);
  Ok = Ok && ExpectU32 ("hevc-sps scl 16x16 2", Sps.SpsScaling.List16x16[2][0], 16u);
  Ok = Ok && ExpectU32 ("hevc-sps scl 16x16 dc 4", Sps.SpsScaling.Dc16x16[4], 8u);
  Ok = Ok && ExpectU32 ("hevc-sps scl 16x16 5", Sps.SpsScaling.List16x16[5][0], 8u);
  Ok = Ok && ExpectU32 ("hevc-sps scl 32x32 0", Sps.SpsScaling.List32x32[0][63], 115u);
  Ok = Ok && ExpectU32 ("hevc-sps scl 32x32 dc 1", Sps.SpsScaling.Dc32x32[1], 9u);
  Ok = Ok && ExpectU32 ("hevc-sps scl 32x32 3", Sps.SpsScaling.List32x32[1][63], 9u);
  Expect ("hevc-sps-main", Ok);
}

/*
 * 320x240 Main10 SPS：没有短期与长期参考、没有缩放表、没有 VUI 与扩展。断言两个位深
 * 都是 2（10 位）与几个“没有”的字段，并核对没有缩放表时的选表结果是 NULL。
 */
static void
TestHevcSpsMain10 (void)
{
  static uint8_t Buf[1024];
  static uint8_t Rbsp[1024];
  HT_SPS_HEAD Head;
  HPHE_SPS   Sps;
  HPHE_ERR   Err;
  HPHE_PPS   Pps;
  VPG_WRITER W;
  int        Ok = 1;

  g_why[0] = '\0';
  memset (&Head, 0, sizeof (Head));
  Head.ProfileIdc = 2u;          /* Main 10 */
  Head.LevelIdc = 120u;          /* Level 4 */
  Head.ChromaFormatIdc = 1u;
  Head.BitDepthLumaMinus8 = 2u;
  Head.BitDepthChromaMinus8 = 2u;
  Head.Width = 320u;
  Head.Height = 240u;
  Head.Log2MaxPocLsbMinus4 = 6u;

  VpgInit (&W, Buf, sizeof (Buf));
  HtBeginNal (&W, 33u, 0u, 1u);
  HtSpsBody (&W, &Head);
  HtSpsPlainTail (&W);
  VpgEndNal (&W);

  Ok = Ok && ExpectU32 ("hevc-sps10 parse",
                        (uint32_t)HpheParseSpsNal (Buf + 4u, W.Len - 4u, Rbsp, sizeof (Rbsp),
                                                  &Sps, &Err), 0u);
  Ok = Ok && ExpectU32 ("hevc-sps10 profile", Sps.ProfileIdc, 2u);
  Ok = Ok && ExpectU32 ("hevc-sps10 level", Sps.LevelIdc, 120u);
  Ok = Ok && ExpectU32 ("hevc-sps10 luma depth", Sps.BitDepthLumaMinus8, 2u);
  Ok = Ok && ExpectU32 ("hevc-sps10 chroma depth", Sps.BitDepthChromaMinus8, 2u);
  Ok = Ok && ExpectU32 ("hevc-sps10 width", Sps.Width, 320u);
  Ok = Ok && ExpectU32 ("hevc-sps10 height", Sps.Height, 240u);
  Ok = Ok && ExpectU32 ("hevc-sps10 poc bits", Sps.Log2MaxPocLsbMinus4, 6u);
  Ok = Ok && ExpectU32 ("hevc-sps10 short rps", Sps.NumShortTermRps, 0u);
  Ok = Ok && ExpectU32 ("hevc-sps10 long term", Sps.LongTermPicsPresent, 0u);
  Ok = Ok && ExpectU32 ("hevc-sps10 vui", Sps.VuiPresent, 0u);
  Ok = Ok && ExpectU32 ("hevc-sps10 scaling", Sps.ScalingListEnabled, 0u);
  Ok = Ok && ExpectU32 ("hevc-sps10 extension", Sps.ExtensionPresent, 0u);
  memset (&Pps, 0, sizeof (Pps));
  Ok = Ok && ExpectU32 ("hevc-sps10 no scaling list",
                        (HpheScalingSelect (&Sps, &Pps, NULL) == NULL) ? 1u : 0u, 1u);
  Expect ("hevc-sps-main10", Ok);
}

/*
 * 单测第 2 条的两个边界：72x64（宽不是 16 的倍数）、1920x1080；色度取样 3（带
 * separate_colour_plane_flag）与 0（单色）；两个位深 4 与 2（12 位与 10 位，两者不同）
 * 与 0、0；log2_max_pic_order_cnt_lsb_minus4 的 0 与 12 两端。
 */
static void
TestHevcSpsBoundary (void)
{
  static uint8_t Buf[1024];
  static uint8_t Rbsp[1024];
  HT_SPS_HEAD Head;
  HPHE_SPS   Sps;
  HPHE_ERR   Err;
  VPG_WRITER W;
  int        Ok = 1;

  g_why[0] = '\0';
  /* 4:4:4（chroma_format_idc 3）与 12 位亮度、10 位色度，72x64。 */
  memset (&Head, 0, sizeof (Head));
  Head.ProfileIdc = 1u;
  Head.LevelIdc = 93u;
  Head.ChromaFormatIdc = 3u;
  Head.SeparateColourPlaneFlag = 1u;
  Head.BitDepthLumaMinus8 = 4u;
  Head.BitDepthChromaMinus8 = 2u;
  Head.Width = 72u;
  Head.Height = 64u;
  Head.Log2MaxPocLsbMinus4 = 0u;
  VpgInit (&W, Buf, sizeof (Buf));
  HtBeginNal (&W, 33u, 0u, 1u);
  HtSpsBody (&W, &Head);
  HtSpsPlainTail (&W);
  VpgEndNal (&W);
  Ok = Ok && ExpectU32 ("hevc-sps-bd 444 parse",
                        (uint32_t)HpheParseSpsNal (Buf + 4u, W.Len - 4u, Rbsp, sizeof (Rbsp),
                                                  &Sps, &Err), 0u);
  Ok = Ok && ExpectU32 ("hevc-sps-bd chroma", Sps.ChromaFormatIdc, 3u);
  Ok = Ok && ExpectU32 ("hevc-sps-bd separate", Sps.SeparateColourPlaneFlag, 1u);
  Ok = Ok && ExpectU32 ("hevc-sps-bd luma depth", Sps.BitDepthLumaMinus8, 4u);
  Ok = Ok && ExpectU32 ("hevc-sps-bd chroma depth", Sps.BitDepthChromaMinus8, 2u);
  Ok = Ok && ExpectU32 ("hevc-sps-bd width", Sps.Width, 72u);
  Ok = Ok && ExpectU32 ("hevc-sps-bd height", Sps.Height, 64u);
  Ok = Ok && ExpectU32 ("hevc-sps-bd poc bits", Sps.Log2MaxPocLsbMinus4, 0u);

  /* 单色（chroma_format_idc 0），1920x1080，POC 16 位（log2 字段的上限 12）。 */
  memset (&Head, 0, sizeof (Head));
  Head.ProfileIdc = 1u;
  Head.LevelIdc = 153u;
  Head.ChromaFormatIdc = 0u;
  Head.BitDepthLumaMinus8 = 0u;
  Head.BitDepthChromaMinus8 = 0u;
  Head.Width = 1920u;
  Head.Height = 1080u;
  Head.Log2MaxPocLsbMinus4 = 12u;
  VpgInit (&W, Buf, sizeof (Buf));
  HtBeginNal (&W, 33u, 0u, 1u);
  HtSpsBody (&W, &Head);
  HtSpsPlainTail (&W);
  VpgEndNal (&W);
  Ok = Ok && ExpectU32 ("hevc-sps-bd mono parse",
                        (uint32_t)HpheParseSpsNal (Buf + 4u, W.Len - 4u, Rbsp, sizeof (Rbsp),
                                                  &Sps, &Err), 0u);
  Ok = Ok && ExpectU32 ("hevc-sps-bd mono chroma", Sps.ChromaFormatIdc, 0u);
  Ok = Ok && ExpectU32 ("hevc-sps-bd mono separate", Sps.SeparateColourPlaneFlag, 0u);
  Ok = Ok && ExpectU32 ("hevc-sps-bd mono width", Sps.Width, 1920u);
  Ok = Ok && ExpectU32 ("hevc-sps-bd mono height", Sps.Height, 1080u);
  Ok = Ok && ExpectU32 ("hevc-sps-bd mono poc bits", Sps.Log2MaxPocLsbMinus4, 12u);

  /* 4:2:2（chroma_format_idc 2），64x64 的下限尺寸，8 位。 */
  memset (&Head, 0, sizeof (Head));
  Head.ProfileIdc = 1u;
  Head.LevelIdc = 93u;
  Head.ChromaFormatIdc = 2u;
  Head.BitDepthLumaMinus8 = 0u;
  Head.BitDepthChromaMinus8 = 0u;
  Head.Width = 64u;
  Head.Height = 64u;
  Head.Log2MaxPocLsbMinus4 = 2u;
  VpgInit (&W, Buf, sizeof (Buf));
  HtBeginNal (&W, 33u, 0u, 1u);
  HtSpsBody (&W, &Head);
  HtSpsPlainTail (&W);
  VpgEndNal (&W);
  Ok = Ok && ExpectU32 ("hevc-sps-bd 422 parse",
                        (uint32_t)HpheParseSpsNal (Buf + 4u, W.Len - 4u, Rbsp, sizeof (Rbsp),
                                                  &Sps, &Err), 0u);
  Ok = Ok && ExpectU32 ("hevc-sps-bd 422 chroma", Sps.ChromaFormatIdc, 2u);
  Ok = Ok && ExpectU32 ("hevc-sps-bd 422 separate", Sps.SeparateColourPlaneFlag, 0u);
  Ok = Ok && ExpectU32 ("hevc-sps-bd 422 width", Sps.Width, 64u);
  Ok = Ok && ExpectU32 ("hevc-sps-bd 422 height", Sps.Height, 64u);
  Ok = Ok && ExpectU32 ("hevc-sps-bd 422 poc bits", Sps.Log2MaxPocLsbMinus4, 2u);
  Expect ("hevc-sps-boundary", Ok);
}

/*
 * num_short_term_ref_pic_sets 的上限 64：RPS 0 是一个负参考，RPS 1～63 都从上一组预测
 * （deltaRps = -1，只保留 deltaRps 那一项），每组因此都是一个 -1 的项。用来核对表容量
 * 与连续预测的推导。
 */
static void
TestHevcSpsRps64 (void)
{
  static uint8_t Buf[2048];
  static uint8_t Rbsp[2048];
  HT_SPS_HEAD Head;
  HPHE_SPS   Sps;
  HPHE_ERR   Err;
  VPG_WRITER W;
  uint32_t   I;
  int        Ok = 1;

  g_why[0] = '\0';
  memset (&Head, 0, sizeof (Head));
  Head.ProfileIdc = 1u;
  Head.LevelIdc = 93u;
  Head.ChromaFormatIdc = 1u;
  Head.Width = 320u;
  Head.Height = 240u;
  Head.Log2MaxPocLsbMinus4 = 4u;
  VpgInit (&W, Buf, sizeof (Buf));
  HtBeginNal (&W, 33u, 0u, 1u);
  HtSpsBody (&W, &Head);
  VpgPutBits (&W, 0u, 1);   /* scaling_list_enabled_flag */
  VpgPutBits (&W, 1u, 1);   /* amp_enabled_flag */
  VpgPutBits (&W, 1u, 1);   /* sample_adaptive_offset_enabled_flag */
  VpgPutBits (&W, 0u, 1);   /* pcm_enabled_flag */
  VpgPutUe (&W, 64u);       /* num_short_term_ref_pic_sets：上限 */
  VpgPutUe (&W, 1u);        /* RPS 0：num_negative_pics */
  VpgPutUe (&W, 0u);        /* num_positive_pics */
  VpgPutUe (&W, 0u);        /* delta_poc_s0_minus1：-1 */
  VpgPutBits (&W, 1u, 1);   /* used_by_curr_pic_s0_flag */
  for (I = 1u; I < 64u; I++) {
    VpgPutBits (&W, 1u, 1); /* inter_ref_pic_set_prediction_flag */
    VpgPutBits (&W, 1u, 1); /* delta_rps_sign */
    VpgPutUe (&W, 0u);      /* abs_delta_rps_minus1：deltaRps = -1 */
    VpgPutBits (&W, 0u, 1); /* j = 0：used 0 */
    VpgPutBits (&W, 0u, 1); /* j = 0：use_delta 0 */
    VpgPutBits (&W, 0u, 1); /* j = 1（NumDeltaPocs）：used 0 */
    VpgPutBits (&W, 1u, 1); /* j = 1：use_delta 1 */
  }
  VpgPutBits (&W, 0u, 1);   /* long_term_ref_pics_present_flag */
  VpgPutBits (&W, 0u, 1);   /* sps_temporal_mvp_enabled_flag */
  VpgPutBits (&W, 0u, 1);   /* strong_intra_smoothing_enabled_flag */
  VpgPutBits (&W, 0u, 1);   /* vui_parameters_present_flag */
  VpgPutBits (&W, 0u, 1);   /* sps_extension_present_flag */
  VpgTrailingBits (&W);
  VpgEndNal (&W);

  Ok = Ok && ExpectU32 ("hevc-sps-rps64 parse",
                        (uint32_t)HpheParseSpsNal (Buf + 4u, W.Len - 4u, Rbsp, sizeof (Rbsp),
                                                  &Sps, &Err), 0u);
  Ok = Ok && ExpectU32 ("hevc-sps-rps64 count", Sps.NumShortTermRps, 64u);
  Ok = Ok && ExpectU32 ("hevc-sps-rps64 first negative", Sps.Rps[0].NumNegative, 1u);
  Ok = Ok && ExpectI32 ("hevc-sps-rps64 first delta", Sps.Rps[0].DeltaPocS0[0], -1);
  Ok = Ok && ExpectU32 ("hevc-sps-rps64 first used", Sps.Rps[0].UsedS0[0], 1u);
  Ok = Ok && ExpectU32 ("hevc-sps-rps64 last negative", Sps.Rps[63].NumNegative, 1u);
  Ok = Ok && ExpectU32 ("hevc-sps-rps64 last positive", Sps.Rps[63].NumPositive, 0u);
  Ok = Ok && ExpectI32 ("hevc-sps-rps64 last delta", Sps.Rps[63].DeltaPocS0[0], -1);
  Ok = Ok && ExpectU32 ("hevc-sps-rps64 last used", Sps.Rps[63].UsedS0[0], 0u);
  Expect ("hevc-sps-rps64", Ok);
}

/* 拼一段 PPS NAL（类型 34）到 Buf，返回长度。 */
static size_t
HtBuildPpsNal (uint8_t *Buf, size_t Cap, const HT_PPS *P)
{
  VPG_WRITER W;

  VpgInit (&W, Buf, Cap);
  HtBeginNal (&W, 34u, 0u, 1u);
  HtPpsBody (&W, P);
  VpgTrailingBits (&W);
  VpgEndNal (&W);
  return W.Len;
}

/*
 * PPS：均匀 2x2 tile 且偏移取端点；非均匀的 20x22 上限、缩放表与环路滤波关闭；
 * 以及两个拒绝（列数 20 越过上限、pps 扩展为 1）。
 */
static void
TestHevcPps (void)
{
  static uint8_t Buf[4096];
  static uint8_t Rbsp[4096];
  HT_PPS   Pp;
  HPHE_PPS Pps;
  HPHE_ERR Err;
  size_t   Len;
  int      Ok = 1;

  g_why[0] = '\0';
  /* (a) 均匀 2x2、量化与偏移的端点。 */
  memset (&Pp, 0, sizeof (Pp));
  Pp.InitQp = -26;
  Pp.CbQp = -12;
  Pp.CrQp = 12;
  Pp.Tiles = 1u;
  Pp.ColsMinus1 = 1u;
  Pp.RowsMinus1 = 1u;
  Pp.Uniform = 1u;
  Pp.Beta = -6;
  Pp.Tc = 6;
  Len = HtBuildPpsNal (Buf, sizeof (Buf), &Pp);
  Ok = Ok && ExpectU32 ("hevc-pps uniform parse",
                        (uint32_t)HpheParsePpsNal (Buf + 4u, Len - 4u, Rbsp, sizeof (Rbsp),
                                                  &Pps, &Err), 0u);
  Ok = Ok && ExpectU32 ("hevc-pps id", Pps.PpsId, 0u);
  Ok = Ok && ExpectU32 ("hevc-pps dependent slices", Pps.DependentSliceSegmentsEnabled, 1u);
  Ok = Ok && ExpectU32 ("hevc-pps extra bits", Pps.NumExtraSliceHeaderBits, 7u);
  Ok = Ok && ExpectU32 ("hevc-pps cabac init", Pps.CabacInitPresent, 1u);
  Ok = Ok && ExpectU32 ("hevc-pps ref idx l0", Pps.NumRefIdxL0DefaultActiveMinus1, 14u);
  Ok = Ok && ExpectU32 ("hevc-pps ref idx l1", Pps.NumRefIdxL1DefaultActiveMinus1, 14u);
  Ok = Ok && ExpectI32 ("hevc-pps init qp", Pps.InitQpMinus26, -26);
  Ok = Ok && ExpectI32 ("hevc-pps cb qp offset", Pps.CbQpOffset, -12);
  Ok = Ok && ExpectI32 ("hevc-pps cr qp offset", Pps.CrQpOffset, 12);
  Ok = Ok && ExpectU32 ("hevc-pps tiles", Pps.TilesEnabled, 1u);
  Ok = Ok && ExpectU32 ("hevc-pps tile cols", Pps.NumTileColumnsMinus1, 1u);
  Ok = Ok && ExpectU32 ("hevc-pps tile rows", Pps.NumTileRowsMinus1, 1u);
  Ok = Ok && ExpectU32 ("hevc-pps uniform spacing", Pps.UniformSpacing, 1u);
  Ok = Ok && ExpectU32 ("hevc-pps wpp", Pps.EntropyCodingSyncEnabled, 1u);
  Ok = Ok && ExpectU32 ("hevc-pps deblock control", Pps.DeblockingFilterControlPresent, 1u);
  Ok = Ok && ExpectU32 ("hevc-pps deblock override", Pps.DeblockingFilterOverrideEnabled, 1u);
  Ok = Ok && ExpectU32 ("hevc-pps deblock disabled", Pps.DeblockingFilterDisabled, 0u);
  Ok = Ok && ExpectI32 ("hevc-pps beta", Pps.BetaOffsetDiv2, -6);
  Ok = Ok && ExpectI32 ("hevc-pps tc", Pps.TcOffsetDiv2, 6);
  Ok = Ok && ExpectU32 ("hevc-pps scaling", Pps.PpsScalingListPresent, 0u);
  Ok = Ok && ExpectU32 ("hevc-pps lists modification", Pps.ListsModificationPresent, 1u);
  Ok = Ok && ExpectU32 ("hevc-pps parallel merge", Pps.Log2ParallelMergeLevelMinus2, 0u);
  Ok = Ok && ExpectU32 ("hevc-pps extension", Pps.ExtensionPresent, 0u);

  /* (b) 非均匀的 20x22（列数 19、行数 21 的上限）、缩放表、去块滤波关闭。 */
  memset (&Pp, 0, sizeof (Pp));
  Pp.InitQp = 25;
  Pp.CbQp = 12;
  Pp.CrQp = -12;
  Pp.Tiles = 1u;
  Pp.ColsMinus1 = 19u;
  Pp.RowsMinus1 = 21u;
  Pp.Uniform = 0u;
  Pp.PpsScaling = 1u;
  Pp.DeblockDisabled = 1u;
  Len = HtBuildPpsNal (Buf, sizeof (Buf), &Pp);
  Ok = Ok && ExpectU32 ("hevc-pps max parse",
                        (uint32_t)HpheParsePpsNal (Buf + 4u, Len - 4u, Rbsp, sizeof (Rbsp),
                                                  &Pps, &Err), 0u);
  Ok = Ok && ExpectU32 ("hevc-pps max cols", Pps.NumTileColumnsMinus1, 19u);
  Ok = Ok && ExpectU32 ("hevc-pps max rows", Pps.NumTileRowsMinus1, 21u);
  Ok = Ok && ExpectU32 ("hevc-pps max uniform", Pps.UniformSpacing, 0u);
  Ok = Ok && ExpectU32 ("hevc-pps max col 0", Pps.ColumnWidthMinus1[0], 1u);
  Ok = Ok && ExpectU32 ("hevc-pps max col 18", Pps.ColumnWidthMinus1[18], 1u);
  Ok = Ok && ExpectU32 ("hevc-pps max row 0", Pps.RowHeightMinus1[0], 1u);
  Ok = Ok && ExpectU32 ("hevc-pps max row 20", Pps.RowHeightMinus1[20], 1u);
  Ok = Ok && ExpectU32 ("hevc-pps max deblock", Pps.DeblockingFilterDisabled, 1u);
  Ok = Ok && ExpectU32 ("hevc-pps max scaling", Pps.PpsScalingListPresent, 1u);
  Ok = Ok && ExpectU32 ("hevc-pps max scl 4x4", Pps.PpsScaling.List4x4[3][0], 15u);
  Ok = Ok && ExpectU32 ("hevc-pps max scl dc 16", Pps.PpsScaling.Dc16x16[0], 10u);
  Ok = Ok && ExpectU32 ("hevc-pps max scl 32x32", Pps.PpsScaling.Dc32x32[1], 9u);
  Ok = Ok && ExpectI32 ("hevc-pps max init qp", Pps.InitQpMinus26, 25);

  /* (c) 列数 20 越过上限：拒绝，字段名与取值。 */
  memset (&Pp, 0, sizeof (Pp));
  Pp.Tiles = 1u;
  Pp.ColsMinus1 = 20u;
  Pp.RowsMinus1 = 1u;
  Pp.Uniform = 1u;
  Len = HtBuildPpsNal (Buf, sizeof (Buf), &Pp);
  Ok = Ok && ExpectU32 ("hevc-pps cols 20",
                        (uint32_t)HpheParsePpsNal (Buf + 4u, Len - 4u, Rbsp, sizeof (Rbsp),
                                                  &Pps, &Err), (uint32_t)HPHE_ERR_RANGE);
  Ok = Ok && ExpectErr ("hevc-pps cols 20 reason", &Err, HPHE_ERR_RANGE,
                        "num_tile_columns_minus1", 20u);

  /* (d) pps_range_extension_flag 为 1 与 pps_scc_extension_flag 为 1：拒绝。 */
  memset (&Pp, 0, sizeof (Pp));
  Pp.ExtensionRange = 1u;
  Len = HtBuildPpsNal (Buf, sizeof (Buf), &Pp);
  Ok = Ok && ExpectU32 ("hevc-pps range ext",
                        (uint32_t)HpheParsePpsNal (Buf + 4u, Len - 4u, Rbsp, sizeof (Rbsp),
                                                  &Pps, &Err),
                        (uint32_t)HPHE_ERR_UNSUPPORTED);
  Ok = Ok && ExpectErr ("hevc-pps range ext reason", &Err, HPHE_ERR_UNSUPPORTED,
                        "pps_range_extension_flag", 1u);
  memset (&Pp, 0, sizeof (Pp));
  Pp.ExtensionScc = 1u;
  Len = HtBuildPpsNal (Buf, sizeof (Buf), &Pp);
  Ok = Ok && ExpectU32 ("hevc-pps scc ext",
                        (uint32_t)HpheParsePpsNal (Buf + 4u, Len - 4u, Rbsp, sizeof (Rbsp),
                                                  &Pps, &Err),
                        (uint32_t)HPHE_ERR_UNSUPPORTED);
  Ok = Ok && ExpectErr ("hevc-pps scc ext reason", &Err, HPHE_ERR_UNSUPPORTED,
                        "pps_scc_extension_flag", 1u);
  /* pps_multilayer_extension_flag 与 pps_3d_extension_flag 各为 1：同样拒绝。 */
  memset (&Pp, 0, sizeof (Pp));
  Pp.ExtensionMultilayer = 1u;
  Len = HtBuildPpsNal (Buf, sizeof (Buf), &Pp);
  Ok = Ok && ExpectU32 ("hevc-pps multilayer ext",
                        (uint32_t)HpheParsePpsNal (Buf + 4u, Len - 4u, Rbsp, sizeof (Rbsp),
                                                  &Pps, &Err),
                        (uint32_t)HPHE_ERR_UNSUPPORTED);
  Ok = Ok && ExpectErr ("hevc-pps multilayer ext reason", &Err, HPHE_ERR_UNSUPPORTED,
                        "pps_multilayer_extension_flag", 1u);
  memset (&Pp, 0, sizeof (Pp));
  Pp.ExtensionThreeD = 1u;
  Len = HtBuildPpsNal (Buf, sizeof (Buf), &Pp);
  Ok = Ok && ExpectU32 ("hevc-pps 3d ext",
                        (uint32_t)HpheParsePpsNal (Buf + 4u, Len - 4u, Rbsp, sizeof (Rbsp),
                                                  &Pps, &Err),
                        (uint32_t)HPHE_ERR_UNSUPPORTED);
  Ok = Ok && ExpectErr ("hevc-pps 3d ext reason", &Err, HPHE_ERR_UNSUPPORTED,
                        "pps_3d_extension_flag", 1u);
  Expect ("hevc-pps", Ok);
}

/*
 * 上右对角扫描次序（6.5.3 的 (6-11)）、缺省缩放表（表 7-5、7-6 与 vk_video.c 的取值）
 * 与选表顺序（PPS 优先、其次 SPS、再次缺省、都没有时 NULL）。
 */
static void
TestHevcScaling (void)
{
  static const uint8_t k_x4[16] = { 0, 0, 1, 0, 1, 2, 0, 1, 2, 3, 1, 2, 3, 2, 3, 3 };
  static const uint8_t k_y4[16] = { 0, 1, 0, 2, 1, 0, 3, 2, 1, 0, 3, 2, 1, 3, 2, 3 };
  static HPHE_SPS   Sps;
  static HPHE_PPS   Pps;
  uint8_t           X[64];
  uint8_t           Y[64];
  HPHE_SCALING      S;
  HPHE_SCALING      Scratch;
  const HPHE_SCALING *Sel;
  uint64_t          Seen;
  uint32_t          I;
  int               Ok = 1;

  g_why[0] = '\0';
  memset (X, 0, sizeof (X));
  memset (Y, 0, sizeof (Y));
  HpheDiagScan (4u, X, Y);
  for (I = 0u; I < 16u; I++) {
    Ok = Ok && ExpectU32 ("hevc-scan 4x4 x", X[I], k_x4[I]);
    Ok = Ok && ExpectU32 ("hevc-scan 4x4 y", Y[I], k_y4[I]);
  }
  HpheDiagScan (8u, X, Y);
  for (I = 0u; I < 10u; I++) {
    Ok = Ok && ExpectU32 ("hevc-scan 8x8 first x", X[I], k_x4[I]);
    Ok = Ok && ExpectU32 ("hevc-scan 8x8 first y", Y[I], k_y4[I]);
  }
  Ok = Ok && ExpectU32 ("hevc-scan 8x8 last x", X[63], 7u);
  Ok = Ok && ExpectU32 ("hevc-scan 8x8 last y", Y[63], 7u);
  Seen = 0u;
  for (I = 0u; I < 64u; I++) {
    Seen |= (uint64_t)1 << ((uint32_t)Y[I] * 8u + (uint32_t)X[I]);
  }
  Ok = Ok && ExpectU32 ("hevc-scan 8x8 covers each position",
                        (uint32_t)((Seen == 0xFFFFFFFFFFFFFFFFull) ? 1u : 0u), 1u);

  HpheScalingDefault (&S);
  Ok = Ok && ExpectU32 ("hevc-default 4x4", S.List4x4[3][15], 16u);
  Ok = Ok && ExpectU32 ("hevc-default 8x8 intra first", S.List8x8[0][0], 16u);
  Ok = Ok && ExpectU32 ("hevc-default 8x8 intra 10", S.List8x8[0][10], 17u);
  Ok = Ok && ExpectU32 ("hevc-default 8x8 intra last", S.List8x8[0][63], 115u);
  Ok = Ok && ExpectU32 ("hevc-default 8x8 inter last", S.List8x8[5][63], 91u);
  Ok = Ok && ExpectU32 ("hevc-default 16x16 last", S.List16x16[2][63], 115u);
  Ok = Ok && ExpectU32 ("hevc-default 32x32 last", S.List32x32[1][63], 91u);
  Ok = Ok && ExpectU32 ("hevc-default dc 16", S.Dc16x16[0], 16u);
  Ok = Ok && ExpectU32 ("hevc-default dc 32", S.Dc32x32[1], 16u);

  memset (&Sps, 0, sizeof (Sps));
  memset (&Pps, 0, sizeof (Pps));
  Ok = Ok && ExpectU32 ("hevc-select none", (HpheScalingSelect (&Sps, &Pps, &Scratch) == NULL) ? 1u : 0u, 1u);
  Sps.ScalingListEnabled = 1u;
  Sel = HpheScalingSelect (&Sps, &Pps, &Scratch);
  Ok = Ok && ExpectU32 ("hevc-select default", (Sel == &Scratch) ? 1u : 0u, 1u);
  Ok = Ok && ExpectU32 ("hevc-select default value", Scratch.List8x8[0][63], 115u);
  Sps.SpsScalingListPresent = 1u;
  Sps.SpsScaling.List4x4[0][0] = 3u;
  Sel = HpheScalingSelect (&Sps, &Pps, &Scratch);
  Ok = Ok && ExpectU32 ("hevc-select sps", (Sel == &Sps.SpsScaling) ? 1u : 0u, 1u);
  Pps.PpsScalingListPresent = 1u;
  Pps.PpsScaling.List4x4[0][0] = 9u;
  Sel = HpheScalingSelect (&Sps, &Pps, &Scratch);
  Ok = Ok && ExpectU32 ("hevc-select pps", (Sel == &Pps.PpsScaling) ? 1u : 0u, 1u);
  Ok = Ok && ExpectU32 ("hevc-select pps value", Sel->List4x4[0][0], 9u);
  Expect ("hevc-scaling", Ok);
}

/*
 * 参数集的拒绝：SPS 的 range 扩展、层号不是 0、截断与缩放表的预测越界。
 */
static void
TestHevcReject (void)
{
  static uint8_t Buf[1024];
  static uint8_t Rbsp[1024];
  static HPHE_SPS Sps;
  HT_SPS_HEAD Head;
  HPHE_ERR   Err;
  VPG_WRITER W;
  int        Ok = 1;

  g_why[0] = '\0';
  memset (&Head, 0, sizeof (Head));
  Head.ProfileIdc = 1u;
  Head.LevelIdc = 93u;
  Head.ChromaFormatIdc = 1u;
  Head.Width = 320u;
  Head.Height = 240u;
  Head.Log2MaxPocLsbMinus4 = 4u;

  /* sps_range_extension_flag 为 1：按不支持拒绝。 */
  VpgInit (&W, Buf, sizeof (Buf));
  HtBeginNal (&W, 33u, 0u, 1u);
  HtSpsBody (&W, &Head);
  HtSpsTailExt (&W, 1u, 0u, 0u, 0u, 0u);
  VpgEndNal (&W);
  Ok = Ok && ExpectU32 ("hevc-rej range ext",
                        (uint32_t)HpheParseSpsNal (Buf + 4u, W.Len - 4u, Rbsp, sizeof (Rbsp),
                                                  &Sps, &Err),
                        (uint32_t)HPHE_ERR_UNSUPPORTED);
  Ok = Ok && ExpectErr ("hevc-rej range ext reason", &Err, HPHE_ERR_UNSUPPORTED,
                        "sps_range_extension_flag", 1u);
  Ok = Ok && ExpectU32 ("hevc-rej range ext flag kept", Sps.RangeExtensionFlag, 1u);

  /* sps_multilayer_extension_flag、sps_3d_extension_flag、sps_scc_extension_flag 各为 1：
     每个标志的字段名与取值逐条核对。 */
  {
    static const char *const k_sps_ext[3] = {
      "sps_multilayer_extension_flag", "sps_3d_extension_flag", "sps_scc_extension_flag"
    };
    uint32_t Case;

    for (Case = 0u; Case < 3u; Case++) {
      memset (&Head, 0, sizeof (Head));
      Head.ProfileIdc = 1u;
      Head.LevelIdc = 93u;
      Head.ChromaFormatIdc = 1u;
      Head.Width = 320u;
      Head.Height = 240u;
      Head.Log2MaxPocLsbMinus4 = 4u;
      VpgInit (&W, Buf, sizeof (Buf));
      HtBeginNal (&W, 33u, 0u, 1u);
      HtSpsBody (&W, &Head);
      HtSpsTailExt (&W, 0u, (Case == 0u) ? 1u : 0u, (Case == 1u) ? 1u : 0u,
                    (Case == 2u) ? 1u : 0u, 0u);
      VpgEndNal (&W);
      Ok = Ok && ExpectU32 ("hevc-rej sps ext flag",
                            (uint32_t)HpheParseSpsNal (Buf + 4u, W.Len - 4u, Rbsp,
                                                      sizeof (Rbsp), &Sps, &Err),
                            (uint32_t)HPHE_ERR_UNSUPPORTED);
      Ok = Ok && ExpectErr ("hevc-rej sps ext flag reason", &Err, HPHE_ERR_UNSUPPORTED,
                            k_sps_ext[Case], 1u);
    }
  }

  /* 高度为 0：字段与取值都要是高度那一个。 */
  memset (&Head, 0, sizeof (Head));
  Head.ProfileIdc = 1u;
  Head.LevelIdc = 93u;
  Head.ChromaFormatIdc = 1u;
  Head.Width = 320u;
  Head.Height = 0u;
  Head.Log2MaxPocLsbMinus4 = 4u;
  VpgInit (&W, Buf, sizeof (Buf));
  HtBeginNal (&W, 33u, 0u, 1u);
  HtSpsBody (&W, &Head);
  HtSpsPlainTail (&W);
  VpgEndNal (&W);
  Ok = Ok && ExpectU32 ("hevc-rej height zero",
                        (uint32_t)HpheParseSpsNal (Buf + 4u, W.Len - 4u, Rbsp, sizeof (Rbsp),
                                                  &Sps, &Err), (uint32_t)HPHE_ERR_SYNTAX);
  Ok = Ok && ExpectErr ("hevc-rej height zero reason", &Err, HPHE_ERR_SYNTAX,
                        "pic_height_in_luma_samples", 0u);

  /* 色度位深 9、亮度位深 0：字段与取值都要是色度那一个。 */
  memset (&Head, 0, sizeof (Head));
  Head.ProfileIdc = 1u;
  Head.LevelIdc = 93u;
  Head.ChromaFormatIdc = 1u;
  Head.BitDepthLumaMinus8 = 0u;
  Head.BitDepthChromaMinus8 = 9u;
  Head.Width = 320u;
  Head.Height = 240u;
  Head.Log2MaxPocLsbMinus4 = 4u;
  VpgInit (&W, Buf, sizeof (Buf));
  HtBeginNal (&W, 33u, 0u, 1u);
  HtSpsBody (&W, &Head);
  HtSpsPlainTail (&W);
  VpgEndNal (&W);
  Ok = Ok && ExpectU32 ("hevc-rej chroma depth",
                        (uint32_t)HpheParseSpsNal (Buf + 4u, W.Len - 4u, Rbsp, sizeof (Rbsp),
                                                  &Sps, &Err), (uint32_t)HPHE_ERR_RANGE);
  Ok = Ok && ExpectErr ("hevc-rej chroma depth reason", &Err, HPHE_ERR_RANGE,
                        "bit_depth_chroma_minus8", 9u);

  /* nuh_layer_id 为 1：单层以外按不支持拒绝。 */
  memset (&Head, 0, sizeof (Head));
  Head.ProfileIdc = 1u;
  Head.LevelIdc = 93u;
  Head.ChromaFormatIdc = 1u;
  Head.Width = 320u;
  Head.Height = 240u;
  Head.Log2MaxPocLsbMinus4 = 4u;
  VpgInit (&W, Buf, sizeof (Buf));
  HtBeginNal (&W, 33u, 1u, 1u);
  HtSpsBody (&W, &Head);
  HtSpsPlainTail (&W);
  VpgEndNal (&W);
  Ok = Ok && ExpectU32 ("hevc-rej layer",
                        (uint32_t)HpheParseSpsNal (Buf + 4u, W.Len - 4u, Rbsp, sizeof (Rbsp),
                                                  &Sps, &Err),
                        (uint32_t)HPHE_ERR_UNSUPPORTED);
  Ok = Ok && ExpectErr ("hevc-rej layer reason", &Err, HPHE_ERR_UNSUPPORTED,
                        "nuh_layer_id", 1u);

  /* SPS 的缩放表：pred_mode 为 0 而 delta 为 1，matrixId 0 没有可引用的表。 */
  memset (&Head, 0, sizeof (Head));
  Head.ProfileIdc = 1u;
  Head.LevelIdc = 93u;
  Head.ChromaFormatIdc = 1u;
  Head.Width = 320u;
  Head.Height = 240u;
  Head.Log2MaxPocLsbMinus4 = 4u;
  VpgInit (&W, Buf, sizeof (Buf));
  HtBeginNal (&W, 33u, 0u, 1u);
  HtSpsBody (&W, &Head);
  VpgPutBits (&W, 1u, 1);   /* scaling_list_enabled_flag */
  VpgPutBits (&W, 1u, 1);   /* sps_scaling_list_data_present_flag */
  VpgPutBits (&W, 0u, 1);   /* 4x4 的 matrixId 0：pred_mode 0 */
  VpgPutUe (&W, 1u);        /* scaling_list_pred_matrix_id_delta：1 越界 */
  VpgTrailingBits (&W);
  VpgEndNal (&W);
  Ok = Ok && ExpectU32 ("hevc-rej scaling delta",
                        (uint32_t)HpheParseSpsNal (Buf + 4u, W.Len - 4u, Rbsp, sizeof (Rbsp),
                                                  &Sps, &Err), (uint32_t)HPHE_ERR_RANGE);
  Ok = Ok && ExpectErr ("hevc-rej scaling delta reason", &Err, HPHE_ERR_RANGE,
                        "scaling_list_pred_matrix_id_delta", 1u);

  /* 截断：给 SPS RBSP 的前 3 个字节，读到 general_profile_compatibility_flag 时不够。 */
  VpgInit (&W, Buf, sizeof (Buf));
  HtBeginNal (&W, 33u, 0u, 1u);
  HtSpsBody (&W, &Head);
  HtSpsPlainTail (&W);
  VpgEndNal (&W);
  Ok = Ok && ExpectU32 ("hevc-rej unescape",
                        (uint32_t)HpheUnescape (Buf + 6u, W.Len - 6u, Rbsp, sizeof (Rbsp),
                                                NULL, &Err), 0u);
  Ok = Ok && ExpectU32 ("hevc-rej truncated",
                        (uint32_t)HpheSpsParse (Rbsp, 3u, &Sps, &Err), (uint32_t)HPHE_ERR_TRUNC);
  Ok = Ok && ExpectErr ("hevc-rej truncated reason", &Err, HPHE_ERR_TRUNC,
                        "general_profile_compatibility_flag", 16u);
  Expect ("hevc-reject", Ok);
}

/* ---- HEVC：片头、POC、参考集、表面与 DXVA（第二部分） ------------------------------------------------------------ */

/* ue(v) 的位数：2 * floor(log2(Value + 1)) + 1。 */
static uint32_t
HtUeBits (uint32_t Value)
{
  uint32_t Code = Value + 1u;
  uint32_t Bits = 0u;

  while (Code != 0u) {
    Code >>= 1;
    Bits++;
  }
  return (2u * Bits) - 1u;
}

/* 在 Data 里找一段字节；找到时返回 1 并写下标。 */
static int
HtFindBytes (const uint8_t *Data, size_t Bytes, const uint8_t *Pat, size_t PatBytes, size_t *At)
{
  size_t I;

  if ((Data == NULL) || (Pat == NULL) || (PatBytes == 0u) || (Bytes < PatBytes)) {
    return 0;
  }
  for (I = 0u; (I + PatBytes) <= Bytes; I++) {
    if (memcmp (Data + I, Pat, PatBytes) == 0) {
      if (At != NULL) {
        *At = I;
      }
      return 1;
    }
  }
  return 0;
}

/* 一份 320x240、CTB 64 的 SPS 与一个 PPS 的缺省取值；各用例按需要改。 */
void
HtHevcDefaults (HPHE_SPS *Sps, HPHE_PPS *Pps)
{
  memset (Sps, 0, sizeof (*Sps));
  memset (Pps, 0, sizeof (*Pps));
  Sps->ChromaFormatIdc = 1u;
  Sps->Width = 320u;
  Sps->Height = 240u;
  Sps->Log2MaxPocLsbMinus4 = 4u;
  Sps->MaxDecPicBufferingMinus1 = 4u;
  Sps->MaxNumReorderPics = 0u;
  Sps->Log2MinLumaCbSizeMinus3 = 0u;
  Sps->Log2DiffMaxMinLumaCbSize = 3u;
  Sps->Log2MinLumaTbSizeMinus2 = 0u;
  Sps->Log2DiffMaxMinLumaTbSize = 3u;
  Pps->PpsId = 0u;
  Pps->SpsId = 0u;
}

/* 一个直接写出的短期集合：-1（用）、-3（不用）、+2（用）。 */
static void
HtRpsSt0 (HPHE_RPS *Rps)
{
  memset (Rps, 0, sizeof (*Rps));
  Rps->NumNegative = 2u;
  Rps->NumPositive = 1u;
  Rps->DeltaPocS0[0] = -1;
  Rps->DeltaPocS0[1] = -3;
  Rps->UsedS0[0] = 1u;
  Rps->UsedS0[1] = 0u;
  Rps->DeltaPocS1[0] = 2;
  Rps->UsedS1[0] = 1u;
}

/* 一个直接写出的短期集合：-1（用）、-3（用）；给切片头帧间预测当参考集合。 */
static void
HtRpsSt1 (HPHE_RPS *Rps)
{
  memset (Rps, 0, sizeof (*Rps));
  Rps->NumNegative = 2u;
  Rps->DeltaPocS0[0] = -1;
  Rps->DeltaPocS0[1] = -3;
  Rps->UsedS0[0] = 1u;
  Rps->UsedS0[1] = 1u;
}

/*
 * 片头的各种写法：IDR（num_extra_slice_header_bits 为 7）、P 片显式短期集合、
 * P 片显式且帧间预测并带两种长期参考、B 片用 SPS 下标（output_flag_present_flag 为 1）、
 * 依赖片段，以及 Irap/Idr/Intra 的组合。另核 wNumBitsForShortTermRPSInSlice 与
 * ucNumDeltaPocsOfRefRpsIdx 不符时的拒绝。
 */
static void
TestHevcSlice (void)
{
  static uint8_t Buf[1024];
  static uint8_t Rbsp[1024];
  HPHE_SPS   Sps;
  HPHE_PPS   Pps;
  HPHE_SLICE Sl;
  HPHE_ERR   Err;
  VPG_WRITER W;
  uint32_t   Bits;
  uint32_t   Rc;
  int        Ok = 1;

  g_why[0] = '\0';

  /* IDR：first 1、no_output 1、pps 0、7 个保留位、I 片。 */
  HtHevcDefaults (&Sps, &Pps);
  Pps.NumExtraSliceHeaderBits = 7u;
  VpgInit (&W, Buf, sizeof (Buf));
  HtBeginNal (&W, 19u, 0u, 1u);
  VpgPutBits (&W, 1u, 1);
  VpgPutBits (&W, 1u, 1);
  VpgPutUe (&W, 0u);
  VpgPutBits (&W, 0u, 7);
  VpgPutUe (&W, 2u);
  VpgTrailingBits (&W);
  VpgEndNal (&W);
  Ok = Ok && ExpectU32 ("hevc-slice idr parse",
                        (uint32_t)HpheSliceParse (Buf + 4u, W.Len - 4u, Rbsp, sizeof (Rbsp),
                                                  &Sps, &Pps, 0u, 0u, &Sl, &Err), 0u);
  Ok = Ok && ExpectU32 ("hevc-slice idr type", Sl.NalType, 19u);
  Ok = Ok && ExpectU32 ("hevc-slice idr flags", Sl.IrapPicFlag, 1u);
  Ok = Ok && ExpectU32 ("hevc-slice idr idr", Sl.IdrPicFlag, 1u);
  Ok = Ok && ExpectU32 ("hevc-slice idr intra", Sl.IntraPicFlag, 1u);
  Ok = Ok && ExpectU32 ("hevc-slice idr first", Sl.FirstSliceSegmentInPicFlag, 1u);
  Ok = Ok && ExpectU32 ("hevc-slice idr no output", Sl.NoOutputOfPriorPicsFlag, 1u);
  Ok = Ok && ExpectU32 ("hevc-slice idr pps", Sl.PpsId, 0u);
  Ok = Ok && ExpectU32 ("hevc-slice idr slice type", Sl.SliceType, 2u);
  Ok = Ok && ExpectU32 ("hevc-slice idr output default", Sl.PicOutputFlag, 1u);
  Ok = Ok && ExpectU32 ("hevc-slice idr rps empty", Sl.ShortTermRps.NumNegative, 0u);

  /* P 片，显式短期集合（SPS 没有集合，因此不写 inter_ref_pic_set_prediction_flag）。 */
  HtHevcDefaults (&Sps, &Pps);
  Sps.NumShortTermRps = 0u;
  Sps.TemporalMvpEnabled = 1u;
  VpgInit (&W, Buf, sizeof (Buf));
  HtBeginNal (&W, 1u, 0u, 1u);
  VpgPutBits (&W, 1u, 1);
  VpgPutUe (&W, 0u);
  VpgPutUe (&W, 1u);       /* P */
  VpgPutBits (&W, 0x5Au, 8); /* slice_pic_order_cnt_lsb */
  VpgPutBits (&W, 0u, 1);  /* short_term_ref_pic_set_sps_flag */
  VpgPutUe (&W, 2u);       /* num_negative_pics */
  VpgPutUe (&W, 0u);       /* num_positive_pics */
  VpgPutUe (&W, 0u);       /* -1 */
  VpgPutBits (&W, 1u, 1);
  VpgPutUe (&W, 1u);       /* -3 */
  VpgPutBits (&W, 0u, 1);
  VpgPutBits (&W, 1u, 1);  /* slice_temporal_mvp_enabled_flag */
  VpgTrailingBits (&W);
  VpgEndNal (&W);
  Bits = HtUeBits (2u) + HtUeBits (0u) + HtUeBits (0u) + 1u + HtUeBits (1u) + 1u;
  Ok = Ok && ExpectU32 ("hevc-slice p parse",
                        (uint32_t)HpheSliceParse (Buf + 4u, W.Len - 4u, Rbsp, sizeof (Rbsp),
                                                  &Sps, &Pps, 0u, Bits, &Sl, &Err), 0u);
  Ok = Ok && ExpectU32 ("hevc-slice p type", Sl.SliceType, HPHE_SLICE_P);
  Ok = Ok && ExpectU32 ("hevc-slice p intra", Sl.IntraPicFlag, 0u);
  Ok = Ok && ExpectU32 ("hevc-slice p poc lsb", Sl.SlicePicOrderCntLsb, 0x5Au);
  Ok = Ok && ExpectU32 ("hevc-slice p sps flag", Sl.ShortTermRefPicSetSpsFlag, 0u);
  Ok = Ok && ExpectU32 ("hevc-slice p negative", Sl.ShortTermRps.NumNegative, 2u);
  Ok = Ok && ExpectI32 ("hevc-slice p s0 0", Sl.ShortTermRps.DeltaPocS0[0], -1);
  Ok = Ok && ExpectI32 ("hevc-slice p s0 1", Sl.ShortTermRps.DeltaPocS0[1], -3);
  Ok = Ok && ExpectU32 ("hevc-slice p used 1", Sl.ShortTermRps.UsedS0[1], 0u);
  Ok = Ok && ExpectU32 ("hevc-slice p bits", Sl.StRpsBits, Bits);
  Ok = Ok && ExpectU32 ("hevc-slice p mvp", Sl.TemporalMvpEnabledFlag, 1u);
  Ok = Ok && ExpectU32 ("hevc-slice p bits mismatch",
                        (uint32_t)HpheSliceParse (Buf + 4u, W.Len - 4u, Rbsp, sizeof (Rbsp),
                                                  &Sps, &Pps, 0u, Bits + 1u, &Sl, &Err),
                        (uint32_t)HPHE_ERR_SYNTAX);
  Ok = Ok && ExpectErr ("hevc-slice p bits reason", &Err, HPHE_ERR_SYNTAX,
                        "wNumBitsForShortTermRPSInSlice", Bits + 1u);

  /* P 片，显式且帧间预测（SPS 有 1 组 {-1 用、-3 用}），并带 lt_idx_sps 与显式长期参考。 */
  HtHevcDefaults (&Sps, &Pps);
  Sps.NumShortTermRps = 1u;
  HtRpsSt1 (&Sps.Rps[0]);
  Sps.LongTermPicsPresent = 1u;
  Sps.NumLongTermSps = 2u;
  Sps.LtPocLsbSps[0] = 1u;
  Sps.LtUsedSps[0] = 1u;
  Sps.LtPocLsbSps[1] = 2u;
  Sps.LtUsedSps[1] = 0u;
  Sps.TemporalMvpEnabled = 0u;
  VpgInit (&W, Buf, sizeof (Buf));
  HtBeginNal (&W, 1u, 0u, 1u);
  VpgPutBits (&W, 1u, 1);
  VpgPutUe (&W, 0u);
  VpgPutUe (&W, 1u);
  VpgPutBits (&W, 0x14u, 8);
  VpgPutBits (&W, 0u, 1);  /* sps flag 0 */
  VpgPutBits (&W, 1u, 1);  /* inter_ref_pic_set_prediction_flag */
  VpgPutUe (&W, 0u);       /* delta_idx_minus1 */
  VpgPutBits (&W, 0u, 1);  /* delta_rps_sign */
  VpgPutUe (&W, 0u);       /* abs_delta_rps_minus1：+1 */
  VpgPutBits (&W, 1u, 1);  /* j = 0 used */
  VpgPutBits (&W, 1u, 1);  /* j = 1 used */
  VpgPutBits (&W, 1u, 1);  /* j = 2 used */
  VpgPutUe (&W, 1u);       /* num_long_term_sps */
  VpgPutUe (&W, 1u);       /* num_long_term_pics */
  VpgPutBits (&W, 1u, 1);  /* lt_idx_sps = 1 */
  VpgPutBits (&W, 0u, 1);  /* delta_poc_msb_present_flag（lt_idx_sps 的项） */
  VpgPutBits (&W, 40u, 8); /* poc_lsb_lt */
  VpgPutBits (&W, 1u, 1);  /* used_by_curr_pic_lt_flag */
  VpgPutBits (&W, 1u, 1);  /* delta_poc_msb_present_flag */
  VpgPutUe (&W, 1u);       /* delta_poc_msb_cycle_lt */
  VpgTrailingBits (&W);
  VpgEndNal (&W);
  Bits = HtUeBits (0u) + 1u + HtUeBits (0u) + 3u + 1u; /* 含 inter_ref_pic_set_prediction_flag */
  Rc = (uint32_t)HpheSliceParse (Buf + 4u, W.Len - 4u, Rbsp, sizeof (Rbsp),
                                 &Sps, &Pps, 2u, Bits, &Sl, &Err);
  Ok = Ok && ExpectU32 ("hevc-slice pred parse", Rc, 0u);
  Ok = Ok && ExpectU32 ("hevc-slice pred flag", Sl.InterRefPicSetPredictionFlag, 1u);
  Ok = Ok && ExpectU32 ("hevc-slice pred delta idx", Sl.DeltaIdxMinus1, 0u);
  Ok = Ok && ExpectI32 ("hevc-slice pred delta rps", Sl.DeltaRps, 1);
  Ok = Ok && ExpectU32 ("hevc-slice pred ref count", Sl.NumDeltaRef, 2u);
  Ok = Ok && ExpectU32 ("hevc-slice pred s0 count", Sl.ShortTermRps.NumNegative, 1u);
  Ok = Ok && ExpectI32 ("hevc-slice pred s0 0", Sl.ShortTermRps.DeltaPocS0[0], -2);
  Ok = Ok && ExpectU32 ("hevc-slice pred s0 used", Sl.ShortTermRps.UsedS0[0], 1u);
  Ok = Ok && ExpectU32 ("hevc-slice pred s1 count", Sl.ShortTermRps.NumPositive, 1u);
  Ok = Ok && ExpectI32 ("hevc-slice pred s1 0", Sl.ShortTermRps.DeltaPocS1[0], 1);
  Ok = Ok && ExpectU32 ("hevc-slice pred lt sps count", Sl.NumLongTermSps, 1u);
  Ok = Ok && ExpectU32 ("hevc-slice pred lt pic count", Sl.NumLongTermPics, 1u);
  Ok = Ok && ExpectU32 ("hevc-slice pred lt idx", Sl.LtIdxSps[0], 1u);
  Ok = Ok && ExpectU32 ("hevc-slice pred lt sps poc", Sl.PocLsbLt[0], 2u);
  Ok = Ok && ExpectU32 ("hevc-slice pred lt sps used", Sl.UsedByCurrPicLt[0], 0u);
  Ok = Ok && ExpectU32 ("hevc-slice pred lt poc", Sl.PocLsbLt[1], 40u);
  Ok = Ok && ExpectU32 ("hevc-slice pred lt used", Sl.UsedByCurrPicLt[1], 1u);
  Ok = Ok && ExpectU32 ("hevc-slice pred lt msb", Sl.DeltaPocMsbPresent[1], 1u);
  Ok = Ok && ExpectU32 ("hevc-slice pred lt cycle", Sl.DeltaPocMsbCycleLt[1], 1u);
  Ok = Ok && ExpectU32 ("hevc-slice pred ref mismatch",
                        (uint32_t)HpheSliceParse (Buf + 4u, W.Len - 4u, Rbsp, sizeof (Rbsp),
                                                  &Sps, &Pps, 3u, Bits, &Sl, &Err),
                        (uint32_t)HPHE_ERR_SYNTAX);
  Ok = Ok && ExpectErr ("hevc-slice pred ref reason", &Err, HPHE_ERR_SYNTAX,
                        "ucNumDeltaPocsOfRefRpsIdx", 3u);

  /* B 片，用 SPS 的第 1 组（3 组下标占 2 位），output_flag_present_flag 为 1。 */
  HtHevcDefaults (&Sps, &Pps);
  Sps.NumShortTermRps = 3u;
  HtRpsSt0 (&Sps.Rps[1]);
  Pps.OutputFlagPresent = 1u;
  Pps.NumExtraSliceHeaderBits = 7u;
  VpgInit (&W, Buf, sizeof (Buf));
  HtBeginNal (&W, 1u, 0u, 1u);
  VpgPutBits (&W, 1u, 1);
  VpgPutUe (&W, 0u);
  VpgPutBits (&W, 0u, 7);
  VpgPutUe (&W, 0u);       /* B */
  VpgPutBits (&W, 0u, 1);  /* pic_output_flag */
  VpgPutBits (&W, 0x33u, 8);
  VpgPutBits (&W, 1u, 1);  /* sps flag */
  VpgPutBits (&W, 1u, 2);  /* short_term_ref_pic_set_idx = 1 */
  VpgTrailingBits (&W);
  VpgEndNal (&W);
  Ok = Ok && ExpectU32 ("hevc-slice b parse",
                        (uint32_t)HpheSliceParse (Buf + 4u, W.Len - 4u, Rbsp, sizeof (Rbsp),
                                                  &Sps, &Pps, 0u, 2u, &Sl, &Err), 0u);
  Ok = Ok && ExpectU32 ("hevc-slice b type", Sl.SliceType, HPHE_SLICE_B);
  Ok = Ok && ExpectU32 ("hevc-slice b output", Sl.PicOutputFlag, 0u);
  Ok = Ok && ExpectU32 ("hevc-slice b idx", Sl.ShortTermRefPicSetIdx, 1u);
  Ok = Ok && ExpectU32 ("hevc-slice b set negative", Sl.ShortTermRps.NumNegative, 2u);
  Ok = Ok && ExpectI32 ("hevc-slice b s1", Sl.ShortTermRps.DeltaPocS1[0], 2);
  Ok = Ok && ExpectU32 ("hevc-slice b bits index", Sl.StRpsBits, 2u);
  Ok = Ok && ExpectU32 ("hevc-slice b bits mismatch",
                        (uint32_t)HpheSliceParse (Buf + 4u, W.Len - 4u, Rbsp, sizeof (Rbsp),
                                                  &Sps, &Pps, 0u, 5u, &Sl, &Err),
                        (uint32_t)HPHE_ERR_SYNTAX);
  Ok = Ok && ExpectErr ("hevc-slice b bits reason", &Err, HPHE_ERR_SYNTAX,
                        "wNumBitsForShortTermRPSInSlice", 5u);

  /* 集合数为 1：没有 short_term_ref_pic_set_idx，位数为 0。 */
  HtHevcDefaults (&Sps, &Pps);
  Sps.NumShortTermRps = 1u;
  HtRpsSt0 (&Sps.Rps[0]);
  Pps.OutputFlagPresent = 1u;
  Pps.NumExtraSliceHeaderBits = 7u;
  VpgInit (&W, Buf, sizeof (Buf));
  HtBeginNal (&W, 1u, 0u, 1u);
  VpgPutBits (&W, 1u, 1);
  VpgPutUe (&W, 0u);
  VpgPutBits (&W, 0u, 7);
  VpgPutUe (&W, 0u);
  VpgPutBits (&W, 0u, 1);
  VpgPutBits (&W, 0x22u, 8);
  VpgPutBits (&W, 1u, 1);  /* sps flag，没有下标位 */
  VpgTrailingBits (&W);
  VpgEndNal (&W);
  Ok = Ok && ExpectU32 ("hevc-slice b one set parse",
                        (uint32_t)HpheSliceParse (Buf + 4u, W.Len - 4u, Rbsp, sizeof (Rbsp),
                                                  &Sps, &Pps, 0u, 0u, &Sl, &Err), 0u);
  Ok = Ok && ExpectU32 ("hevc-slice b one set idx", Sl.ShortTermRefPicSetIdx, 0u);
  Ok = Ok && ExpectU32 ("hevc-slice b one set bits", Sl.StRpsBits, 0u);

  /* 集合数为 7：short_term_ref_pic_set_idx 占 3 位。 */
  HtHevcDefaults (&Sps, &Pps);
  Sps.NumShortTermRps = 7u;
  HtRpsSt0 (&Sps.Rps[5]);
  Pps.OutputFlagPresent = 0u;
  Pps.NumExtraSliceHeaderBits = 0u;
  VpgInit (&W, Buf, sizeof (Buf));
  HtBeginNal (&W, 1u, 0u, 1u);
  VpgPutBits (&W, 1u, 1);
  VpgPutUe (&W, 0u);
  VpgPutUe (&W, 0u);
  VpgPutBits (&W, 0x11u, 8);
  VpgPutBits (&W, 1u, 1);  /* sps flag */
  VpgPutBits (&W, 5u, 3);  /* short_term_ref_pic_set_idx */
  VpgTrailingBits (&W);
  VpgEndNal (&W);
  Ok = Ok && ExpectU32 ("hevc-slice b seven sets parse",
                        (uint32_t)HpheSliceParse (Buf + 4u, W.Len - 4u, Rbsp, sizeof (Rbsp),
                                                  &Sps, &Pps, 0u, 3u, &Sl, &Err), 0u);
  Ok = Ok && ExpectU32 ("hevc-slice b seven sets idx", Sl.ShortTermRefPicSetIdx, 5u);
  Ok = Ok && ExpectU32 ("hevc-slice b seven sets bits", Sl.StRpsBits, 3u);
  Ok = Ok && ExpectU32 ("hevc-slice b seven sets negative", Sl.ShortTermRps.NumNegative, 2u);

  /* 依赖片段：first 0、dependent 1、5 位的地址（320x240、CTB 64 为 20 个 CTB）。 */
  HtHevcDefaults (&Sps, &Pps);
  Pps.DependentSliceSegmentsEnabled = 1u;
  VpgInit (&W, Buf, sizeof (Buf));
  HtBeginNal (&W, 1u, 0u, 1u);
  VpgPutBits (&W, 0u, 1);
  VpgPutUe (&W, 0u);
  VpgPutBits (&W, 1u, 1);  /* dependent_slice_segment_flag */
  VpgPutBits (&W, 19u, 5); /* slice_segment_address */
  VpgTrailingBits (&W);
  VpgEndNal (&W);
  Ok = Ok && ExpectU32 ("hevc-slice dep parse",
                        (uint32_t)HpheSliceParse (Buf + 4u, W.Len - 4u, Rbsp, sizeof (Rbsp),
                                                  &Sps, &Pps, 0u, 0u, &Sl, &Err), 0u);
  Ok = Ok && ExpectU32 ("hevc-slice dep first", Sl.FirstSliceSegmentInPicFlag, 0u);
  Ok = Ok && ExpectU32 ("hevc-slice dep flag", Sl.DependentSliceSegment, 1u);
  Ok = Ok && ExpectU32 ("hevc-slice dep address", Sl.SliceSegmentAddress, 19u);
  Ok = Ok && ExpectU32 ("hevc-slice dep intra", Sl.IntraPicFlag, 0u);

  /* Irap/Idr/Intra 的组合：CRA 的 I 片、非 IRAP 的 I 片、非 IRAP 的 P 片。 */
  HtHevcDefaults (&Sps, &Pps);
  Sps.NumShortTermRps = 0u;
  VpgInit (&W, Buf, sizeof (Buf));
  HtBeginNal (&W, 21u, 0u, 1u);
  VpgPutBits (&W, 1u, 1);
  VpgPutBits (&W, 0u, 1);  /* no_output */
  VpgPutUe (&W, 0u);
  VpgPutUe (&W, 2u);
  VpgPutBits (&W, 0u, 8);
  VpgPutBits (&W, 0u, 1);  /* 显式空集合（SPS 没有集合） */
  VpgPutUe (&W, 0u);
  VpgPutUe (&W, 0u);
  VpgTrailingBits (&W);
  VpgEndNal (&W);
  Ok = Ok && ExpectU32 ("hevc-slice cra parse",
                        (uint32_t)HpheSliceParse (Buf + 4u, W.Len - 4u, Rbsp, sizeof (Rbsp),
                                                  &Sps, &Pps, 0u, 2u, &Sl, &Err), 0u);
  Ok = Ok && ExpectU32 ("hevc-slice cra irap", Sl.IrapPicFlag, 1u);
  Ok = Ok && ExpectU32 ("hevc-slice cra idr", Sl.IdrPicFlag, 0u);
  Ok = Ok && ExpectU32 ("hevc-slice cra intra", Sl.IntraPicFlag, 1u);
  VpgInit (&W, Buf, sizeof (Buf));
  HtBeginNal (&W, 1u, 0u, 1u);
  VpgPutBits (&W, 1u, 1);
  VpgPutUe (&W, 0u);
  VpgPutUe (&W, 2u);
  VpgPutBits (&W, 0u, 8);
  VpgPutBits (&W, 0u, 1);  /* 显式空集合（SPS 没有集合） */
  VpgPutUe (&W, 0u);
  VpgPutUe (&W, 0u);
  VpgTrailingBits (&W);
  VpgEndNal (&W);
  Ok = Ok && ExpectU32 ("hevc-slice i parse",
                        (uint32_t)HpheSliceParse (Buf + 4u, W.Len - 4u, Rbsp, sizeof (Rbsp),
                                                  &Sps, &Pps, 0u, 2u, &Sl, &Err), 0u);
  Ok = Ok && ExpectU32 ("hevc-slice i irap", Sl.IrapPicFlag, 0u);
  Ok = Ok && ExpectU32 ("hevc-slice i idr", Sl.IdrPicFlag, 0u);
  Ok = Ok && ExpectU32 ("hevc-slice i intra", Sl.IntraPicFlag, 1u);
  VpgInit (&W, Buf, sizeof (Buf));
  HtBeginNal (&W, 1u, 0u, 1u);
  VpgPutBits (&W, 1u, 1);
  VpgPutUe (&W, 0u);
  VpgPutUe (&W, 1u);
  VpgPutBits (&W, 0u, 8);
  VpgPutBits (&W, 0u, 1);  /* 显式空集合（SPS 没有集合） */
  VpgPutUe (&W, 0u);
  VpgPutUe (&W, 0u);
  VpgTrailingBits (&W);
  VpgEndNal (&W);
  Ok = Ok && ExpectU32 ("hevc-slice p combo parse",
                        (uint32_t)HpheSliceParse (Buf + 4u, W.Len - 4u, Rbsp, sizeof (Rbsp),
                                                  &Sps, &Pps, 0u, 2u, &Sl, &Err), 0u);
  Ok = Ok && ExpectU32 ("hevc-slice p combo irap", Sl.IrapPicFlag, 0u);
  Ok = Ok && ExpectU32 ("hevc-slice p combo idr", Sl.IdrPicFlag, 0u);
  Ok = Ok && ExpectU32 ("hevc-slice p combo intra", Sl.IntraPicFlag, 0u);
  Expect ("hevc-slice", Ok);
}

/* 8.3.1：IDR 复位、POC 低位的回绕与高位段、CRA 的 no_output、负值与大值、溢出。 */
static void
TestHevcPoc (void)
{
  HPHE_SPS      Sps;
  HPHE_PPS      Pps;
  HPHE_SLICE    Sl;
  HPHE_POC_STATE Prev;
  HPHE_ERR      Err;
  int32_t       Poc = 0;
  int           Ok = 1;

  g_why[0] = '\0';
  HtHevcDefaults (&Sps, &Pps);
  memset (&Sl, 0, sizeof (Sl));
  memset (&Prev, 0, sizeof (Prev));

  Sl.IdrPicFlag = 1u;
  Sl.IrapPicFlag = 1u;
  Prev.PrevTid0PocMsb = 123456;
  Prev.PrevTid0PocLsb = 77;
  Ok = Ok && ExpectU32 ("hevc-poc idr",
                        (uint32_t)HphePocDerive (&Sps, &Sl, &Prev, &Poc, &Err), 0u);
  Ok = Ok && ExpectI32 ("hevc-poc idr value", Poc, 0);
  Sl.IdrPicFlag = 0u;

  Sl.IrapPicFlag = 0u;
  Sl.SlicePicOrderCntLsb = 5u;
  Prev.PrevTid0PocMsb = 0;
  Prev.PrevTid0PocLsb = 250;
  Ok = Ok && ExpectU32 ("hevc-poc wrap up",
                        (uint32_t)HphePocDerive (&Sps, &Sl, &Prev, &Poc, &Err), 0u);
  Ok = Ok && ExpectI32 ("hevc-poc wrap up value", Poc, 261);
  Prev.PrevTid0PocMsb = 256;
  Prev.PrevTid0PocLsb = 5;
  Sl.SlicePicOrderCntLsb = 250u;
  Ok = Ok && ExpectU32 ("hevc-poc wrap down",
                        (uint32_t)HphePocDerive (&Sps, &Sl, &Prev, &Poc, &Err), 0u);
  Ok = Ok && ExpectI32 ("hevc-poc wrap down value", Poc, 250);
  Prev.PrevTid0PocLsb = 0;
  Prev.PrevTid0PocMsb = 0;
  Sl.SlicePicOrderCntLsb = 128u; /* 恰好一半时不跨段 */
  Ok = Ok && ExpectU32 ("hevc-poc half",
                        (uint32_t)HphePocDerive (&Sps, &Sl, &Prev, &Poc, &Err), 0u);
  Ok = Ok && ExpectI32 ("hevc-poc half value", Poc, 128);

  Sl.IrapPicFlag = 1u;
  Sl.NoOutputOfPriorPicsFlag = 1u;
  Sl.SlicePicOrderCntLsb = 100u;
  Prev.PrevTid0PocMsb = 999;
  Prev.PrevTid0PocLsb = 99;
  Ok = Ok && ExpectU32 ("hevc-poc cra reset",
                        (uint32_t)HphePocDerive (&Sps, &Sl, &Prev, &Poc, &Err), 0u);
  Ok = Ok && ExpectI32 ("hevc-poc cra reset value", Poc, 100);

  Sl.IrapPicFlag = 0u;
  Prev.PrevTid0PocMsb = -1000000;
  Prev.PrevTid0PocLsb = 100;
  Sl.SlicePicOrderCntLsb = 101u;
  Ok = Ok && ExpectU32 ("hevc-poc negative",
                        (uint32_t)HphePocDerive (&Sps, &Sl, &Prev, &Poc, &Err), 0u);
  Ok = Ok && ExpectI32 ("hevc-poc negative value", Poc, -999899);
  Prev.PrevTid0PocMsb = 2000000000;
  Prev.PrevTid0PocLsb = 100;
  Sl.SlicePicOrderCntLsb = 200u;
  Ok = Ok && ExpectU32 ("hevc-poc big",
                        (uint32_t)HphePocDerive (&Sps, &Sl, &Prev, &Poc, &Err), 0u);
  Ok = Ok && ExpectI32 ("hevc-poc big value", Poc, 2000000200);
  Prev.PrevTid0PocMsb = 2147483500;
  Ok = Ok && ExpectU32 ("hevc-poc overflow",
                        (uint32_t)HphePocDerive (&Sps, &Sl, &Prev, &Poc, &Err),
                        (uint32_t)HPHE_ERR_RANGE);
  Ok = Ok && ExpectErr ("hevc-poc overflow reason", &Err, HPHE_ERR_RANGE,
                        "CurrPicOrderCntVal", 2147483700u);

  /* 更新 prevTid0Pic：TemporalId 0 的图更新，TemporalId 1 的图不更新。 */
  memset (&Prev, 0, sizeof (Prev));
  Sl.TemporalId = 0u;
  Sl.SlicePicOrderCntLsb = 5u;
  HphePocUpdate (&Prev, &Sl, 261);
  Ok = Ok && ExpectI32 ("hevc-poc update msb", Prev.PrevTid0PocMsb, 256);
  Ok = Ok && ExpectI32 ("hevc-poc update lsb", Prev.PrevTid0PocLsb, 5);
  Sl.TemporalId = 1u;
  Sl.SlicePicOrderCntLsb = 9u;
  HphePocUpdate (&Prev, &Sl, 9);
  Ok = Ok && ExpectI32 ("hevc-poc update tid1 lsb", Prev.PrevTid0PocLsb, 5);
  Expect ("hevc-poc", Ok);
}

/* 8.3.2：短期与长期参考的配对、同一 POC 低位的两个长期参考、参考缺失的拒绝。 */
static void
TestHevcRps (void)
{
  HPHE_SPS    Sps;
  HPHE_PPS    Pps;
  HPHE_SLICE  Sl;
  HPHE_DPB    Dpb;
  HPHE_REF_SET Set;
  HPHE_ERR    Err;
  int         Ok = 1;

  g_why[0] = '\0';
  HtHevcDefaults (&Sps, &Pps);
  memset (&Sl, 0, sizeof (Sl));
  memset (&Set, 0, sizeof (Set));
  Sl.ShortTermRps.NumNegative = 2u;
  Sl.ShortTermRps.DeltaPocS0[0] = -1;
  Sl.ShortTermRps.DeltaPocS0[1] = -3;
  Sl.ShortTermRps.UsedS0[0] = 1u;
  Sl.ShortTermRps.UsedS0[1] = 1u;
  Sl.ShortTermRps.NumPositive = 1u;
  Sl.ShortTermRps.DeltaPocS1[0] = 2;
  Sl.ShortTermRps.UsedS1[0] = 1u;
  Sl.NumLongTermSps = 0u;
  Sl.NumLongTermPics = 2u;
  Sl.PocLsbLt[0] = 40u;
  Sl.PocLsbLt[1] = 40u;
  Sl.UsedByCurrPicLt[0] = 1u;
  Sl.UsedByCurrPicLt[1] = 1u;
  Sl.DeltaPocMsbPresent[0] = 1u;
  Sl.DeltaPocMsbPresent[1] = 1u;
  Sl.DeltaPocMsbCycleLt[0] = 0u;
  Sl.DeltaPocMsbCycleLt[1] = 1u;

  HpheDpbClear (&Dpb);
  (void)HpheDpbAdd (&Dpb, 0u, 99, 0u, &Err);
  (void)HpheDpbAdd (&Dpb, 1u, 97, 0u, &Err);
  (void)HpheDpbAdd (&Dpb, 2u, 102, 0u, &Err);
  (void)HpheDpbAdd (&Dpb, 3u, 40, 1u, &Err);
  (void)HpheDpbAdd (&Dpb, 4u, -216, 1u, &Err);
  Ok = Ok && ExpectU32 ("hevc-rps derive",
                        (uint32_t)HpheRpsDerive (&Sps, &Sl, 100, &Dpb, &Set, &Err), 0u);
  Ok = Ok && ExpectU32 ("hevc-rps ref list", Set.RefListCount, 5u);
  Ok = Ok && ExpectU32 ("hevc-rps before count", Set.NumBefore, 2u);
  Ok = Ok && ExpectU32 ("hevc-rps before 0", Set.StCurrBefore[0], 0u);
  Ok = Ok && ExpectU32 ("hevc-rps before 1", Set.StCurrBefore[1], 1u);
  Ok = Ok && ExpectU32 ("hevc-rps after count", Set.NumAfter, 1u);
  Ok = Ok && ExpectU32 ("hevc-rps after 0", Set.StCurrAfter[0], 2u);
  Ok = Ok && ExpectU32 ("hevc-rps before unused", Set.StCurrBefore[2], 0xFFFFFFFFu);
  Ok = Ok && ExpectU32 ("hevc-rps lt count", Set.NumLt, 2u);
  Ok = Ok && ExpectU32 ("hevc-rps lt 0", Set.LtCurr[0], 3u);
  Ok = Ok && ExpectU32 ("hevc-rps lt 1", Set.LtCurr[1], 4u);
  Ok = Ok && ExpectI32 ("hevc-rps lt poc 0", Set.RefList[3].Poc, 40);
  Ok = Ok && ExpectI32 ("hevc-rps lt poc 1", Set.RefList[4].Poc, -216);
  Ok = Ok && ExpectU32 ("hevc-rps lt flag", Set.RefList[4].LongTerm, 1u);
  Ok = Ok && ExpectI32 ("hevc-rps poc list", Set.RefList[2].Poc, 102);

  Dpb.Pic[0].Valid = 0u;
  Ok = Ok && ExpectU32 ("hevc-rps missing",
                        (uint32_t)HpheRpsDerive (&Sps, &Sl, 100, &Dpb, &Set, &Err),
                        (uint32_t)HPHE_ERR_STATE);
  Ok = Ok && ExpectErr ("hevc-rps missing reason", &Err, HPHE_ERR_STATE,
                        "RefPicSetStCurrBefore", 99u);
  Dpb.Pic[0].Valid = 1u;
  Dpb.Pic[3].Valid = 0u;
  Ok = Ok && ExpectU32 ("hevc-rps missing lt",
                        (uint32_t)HpheRpsDerive (&Sps, &Sl, 100, &Dpb, &Set, &Err),
                        (uint32_t)HPHE_ERR_STATE);
  Ok = Ok && ExpectErr ("hevc-rps missing lt reason", &Err, HPHE_ERR_STATE,
                        "RefPicSetLtCurr", 40u);
  Expect ("hevc-rps", Ok);
}

/* 表面分配：跳过已分配的号与被 DPB 占用的号；17 个号都占着时拒绝。 */
static void
TestHevcSurface (void)
{
  HPHE_SURFACES Surf;
  HPHE_DPB      Dpb;
  HPHE_ERR      Err;
  uint32_t      S = 0u;
  uint32_t      I;
  int           Ok = 1;

  g_why[0] = '\0';
  HpheSurfacesClear (&Surf);
  HpheDpbClear (&Dpb);
  for (I = 0u; I < 5u; I++) {
    Surf.Used[I] = 1u;
  }
  Surf.Count = 5u;
  (void)HpheDpbAdd (&Dpb, 5u, 0, 0u, &Err);
  (void)HpheDpbAdd (&Dpb, 6u, 0, 0u, &Err);
  (void)HpheDpbAdd (&Dpb, 7u, 0, 0u, &Err);
  Ok = Ok && ExpectU32 ("hevc-surface alloc",
                        (uint32_t)HpheSurfaceAlloc (&Surf, &Dpb, &S, &Err), 0u);
  Ok = Ok && ExpectU32 ("hevc-surface index", S, 8u);
  Ok = Ok && ExpectU32 ("hevc-surface count", Surf.Count, 6u);
  HpheSurfaceRelease (&Surf, S);
  Ok = Ok && ExpectU32 ("hevc-surface release", Surf.Count, 5u);
  HpheSurfaceRelease (&Surf, 8u);
  Ok = Ok && ExpectU32 ("hevc-surface release free", Surf.Used[8], 0u);

  HpheSurfacesClear (&Surf);
  for (I = 0u; I < HPHE_SURFACE_POOL; I++) {
    Surf.Used[I] = 1u;
  }
  Surf.Count = HPHE_SURFACE_POOL;
  HpheDpbClear (&Dpb);
  Ok = Ok && ExpectU32 ("hevc-surface pool full",
                        (uint32_t)HpheSurfaceAlloc (&Surf, NULL, &S, &Err),
                        (uint32_t)HPHE_ERR_RANGE);
  Ok = Ok && ExpectErr ("hevc-surface pool reason", &Err, HPHE_ERR_RANGE,
                        "surface pool", HPHE_SURFACE_POOL);
  Expect ("hevc-surface", Ok);
}

/* 三种 DXVA 结构：逐字段核对 PicParams、Qmatrix 与片控制，并覆盖 SDK 的边界取值。 */
static void
TestHevcDxva (void)
{
  static uint8_t Buf[8192];
  static uint8_t Frame[8192];
  static HPHE_NAL Nals[600];
  static DXVA_Slice_HEVC_Short SliceBuf[600];
  HPHE_SPS    Sps;
  HPHE_PPS    Pps;
  HPHE_SLICE  Sl;
  HPHE_REF_SET Set;
  HPHE_ERR    Err;
  DXVA_PicParams_HEVC Params;
  DXVA_Qmatrix_HEVC   Qmatrix;
  VPG_WRITER W;
  uint32_t   I;
  uint32_t   Count;
  size_t     Bytes = 0u;
  int        Ok = 1;

  g_why[0] = '\0';
  HtHevcDefaults (&Sps, &Pps);
  memset (&Sl, 0, sizeof (Sl));
  memset (&Set, 0, sizeof (Set));
  Sps.BitDepthLumaMinus8 = 2u;
  Sps.BitDepthChromaMinus8 = 2u;
  Sps.Log2MaxPocLsbMinus4 = 2u;
  Sps.MaxNumReorderPics = 1u;
  Sps.MaxTransformHierarchyDepthInter = 2u;
  Sps.MaxTransformHierarchyDepthIntra = 1u;
  Sps.NumShortTermRps = 2u;
  Sps.NumLongTermSps = 32u;
  Sps.ScalingListEnabled = 1u;
  Sps.AmpEnabled = 1u;
  Sps.SaoEnabled = 1u;
  Sps.PcmEnabled = 1u;
  Sps.PcmBitDepthLumaMinus1 = 9u;
  Sps.PcmBitDepthChromaMinus1 = 9u;
  Sps.Log2MinPcmCbSizeMinus3 = 0u;
  Sps.Log2DiffMaxMinPcmCbSize = 1u;
  Sps.PcmLoopFilterDisabled = 1u;
  Sps.LongTermPicsPresent = 1u;
  Sps.TemporalMvpEnabled = 1u;
  Sps.StrongIntraSmoothing = 1u;

  Pps.DependentSliceSegmentsEnabled = 1u;
  Pps.OutputFlagPresent = 1u;
  Pps.NumExtraSliceHeaderBits = 7u;
  Pps.SignDataHidingEnabled = 1u;
  Pps.CabacInitPresent = 1u;
  Pps.NumRefIdxL0DefaultActiveMinus1 = 14u;
  Pps.NumRefIdxL1DefaultActiveMinus1 = 14u;
  Pps.InitQpMinus26 = -26;
  Pps.ConstrainedIntraPred = 1u;
  Pps.TransformSkipEnabled = 1u;
  Pps.CuQpDeltaEnabled = 1u;
  Pps.DiffCuQpDeltaDepth = 2u;
  Pps.CbQpOffset = -12;
  Pps.CrQpOffset = 12;
  Pps.SliceChromaQpOffsetsPresent = 1u;
  Pps.WeightedPred = 1u;
  Pps.WeightedBipred = 1u;
  Pps.TransquantBypassEnabled = 1u;
  Pps.TilesEnabled = 1u;
  Pps.EntropyCodingSyncEnabled = 1u;
  Pps.NumTileColumnsMinus1 = 19u;
  Pps.NumTileRowsMinus1 = 21u;
  Pps.UniformSpacing = 0u;
  Pps.TilesEnabled = 1u;
  Pps.LoopFilterAcrossTilesEnabled = 1u;
  Pps.LoopFilterAcrossSlicesEnabled = 1u;
  Pps.DeblockingFilterControlPresent = 1u;
  Pps.DeblockingFilterOverrideEnabled = 1u;
  Pps.BetaOffsetDiv2 = 6;
  Pps.TcOffsetDiv2 = -6;
  Pps.ListsModificationPresent = 1u;
  Pps.Log2ParallelMergeLevelMinus2 = 2u;
  Pps.SliceSegmentHeaderExtensionPresent = 1u;
  for (I = 0u; I < 19u; I++) {
    Pps.ColumnWidthMinus1[I] = I + 1u;
  }
  for (I = 0u; I < 21u; I++) {
    Pps.RowHeightMinus1[I] = I + 1u;
  }

  Sl.IrapPicFlag = 0u;
  Sl.IdrPicFlag = 0u;
  Sl.IntraPicFlag = 1u;
  Sl.SliceType = HPHE_SLICE_I;
  Sl.ShortTermRefPicSetSpsFlag = 1u;
  Sl.StRpsBits = 2u;
  HpheRefSetClear (&Set);
  Set.RefListCount = 2u;
  Set.RefList[0].Valid = 1u;
  Set.RefList[0].Surface = 4u;
  Set.RefList[0].Poc = -1;
  Set.RefList[0].LongTerm = 0u;
  Set.RefList[1].Valid = 1u;
  Set.RefList[1].Surface = 5u;
  Set.RefList[1].Poc = -3;
  Set.RefList[1].LongTerm = 1u;
  Set.StCurrBefore[0] = 0u;
  Set.StCurrAfter[0] = 1u;
  Set.NumBefore = 1u;
  Set.NumAfter = 1u;

  Ok = Ok && ExpectU32 ("hevc-dxva fill",
                        (uint32_t)HpheFillPicParams (&Sps, &Pps, &Sl, 6u, &Set, -1000000,
                                                     0x12345678u, &Params, &Err), 0u);
  Ok = Ok && ExpectU32 ("hevc-dxva min cb width", Params.PicWidthInMinCbsY, 40u);
  Ok = Ok && ExpectU32 ("hevc-dxva min cb height", Params.PicHeightInMinCbsY, 30u);
  Ok = Ok && ExpectU32 ("hevc-dxva chroma", Params.chroma_format_idc, 1u);
  Ok = Ok && ExpectU32 ("hevc-dxva separate plane", Params.separate_colour_plane_flag, 0u);
  Ok = Ok && ExpectU32 ("hevc-dxva luma depth", Params.bit_depth_luma_minus8, 2u);
  Ok = Ok && ExpectU32 ("hevc-dxva chroma depth", Params.bit_depth_chroma_minus8, 2u);
  Ok = Ok && ExpectU32 ("hevc-dxva poc bits", Params.log2_max_pic_order_cnt_lsb_minus4, 2u);
  Ok = Ok && ExpectU32 ("hevc-dxva reorder", Params.NoPicReorderingFlag, 0u);
  Ok = Ok && ExpectU32 ("hevc-dxva curr pic", Params.CurrPic.bPicEntry, 6u);
  Ok = Ok && ExpectU32 ("hevc-dxva dpb", Params.sps_max_dec_pic_buffering_minus1, 4u);
  Ok = Ok && ExpectU32 ("hevc-dxva min cb log2", Params.log2_min_luma_coding_block_size_minus3,
                        0u);
  Ok = Ok && ExpectU32 ("hevc-dxva ctb log2", Params.log2_diff_max_min_luma_coding_block_size,
                        3u);
  Ok = Ok && ExpectU32 ("hevc-dxva hier inter", Params.max_transform_hierarchy_depth_inter, 2u);
  Ok = Ok && ExpectU32 ("hevc-dxva hier intra", Params.max_transform_hierarchy_depth_intra, 1u);
  Ok = Ok && ExpectU32 ("hevc-dxva short sets", Params.num_short_term_ref_pic_sets, 2u);
  Ok = Ok && ExpectU32 ("hevc-dxva long sets", Params.num_long_term_ref_pics_sps, 32u);
  Ok = Ok && ExpectU32 ("hevc-dxva ref l0", Params.num_ref_idx_l0_default_active_minus1, 14u);
  Ok = Ok && ExpectU32 ("hevc-dxva ref l1", Params.num_ref_idx_l1_default_active_minus1, 14u);
  Ok = Ok && ExpectI32 ("hevc-dxva init qp", Params.init_qp_minus26, -26);
  Ok = Ok && ExpectU32 ("hevc-dxva delta ref", Params.ucNumDeltaPocsOfRefRpsIdx, 0u);
  Ok = Ok && ExpectU32 ("hevc-dxva rps bits", Params.wNumBitsForShortTermRPSInSlice, 2u);
  Ok = Ok && ExpectU32 ("hevc-dxva scaling", Params.scaling_list_enabled_flag, 1u);
  Ok = Ok && ExpectU32 ("hevc-dxva amp", Params.amp_enabled_flag, 1u);
  Ok = Ok && ExpectU32 ("hevc-dxva sao", Params.sample_adaptive_offset_enabled_flag, 1u);
  Ok = Ok && ExpectU32 ("hevc-dxva pcm", Params.pcm_enabled_flag, 1u);
  Ok = Ok && ExpectU32 ("hevc-dxva pcm luma", Params.pcm_sample_bit_depth_luma_minus1, 9u);
  Ok = Ok && ExpectU32 ("hevc-dxva pcm chroma", Params.pcm_sample_bit_depth_chroma_minus1, 9u);
  Ok = Ok && ExpectU32 ("hevc-dxva pcm loop", Params.pcm_loop_filter_disabled_flag, 1u);
  Ok = Ok && ExpectU32 ("hevc-dxva long term", Params.long_term_ref_pics_present_flag, 1u);
  Ok = Ok && ExpectU32 ("hevc-dxva mvp", Params.sps_temporal_mvp_enabled_flag, 1u);
  Ok = Ok && ExpectU32 ("hevc-dxva intra smoothing", Params.strong_intra_smoothing_enabled_flag,
                        1u);
  Ok = Ok && ExpectU32 ("hevc-dxva dependent", Params.dependent_slice_segments_enabled_flag, 1u);
  Ok = Ok && ExpectU32 ("hevc-dxva output flag", Params.output_flag_present_flag, 1u);
  Ok = Ok && ExpectU32 ("hevc-dxva extra bits", Params.num_extra_slice_header_bits, 7u);
  Ok = Ok && ExpectU32 ("hevc-dxva sign hiding", Params.sign_data_hiding_enabled_flag, 1u);
  Ok = Ok && ExpectU32 ("hevc-dxva cabac init", Params.cabac_init_present_flag, 1u);
  Ok = Ok && ExpectU32 ("hevc-dxva constrained", Params.constrained_intra_pred_flag, 1u);
  Ok = Ok && ExpectU32 ("hevc-dxva transform skip", Params.transform_skip_enabled_flag, 1u);
  Ok = Ok && ExpectU32 ("hevc-dxva cu qp", Params.cu_qp_delta_enabled_flag, 1u);
  Ok = Ok && ExpectU32 ("hevc-dxva chroma qp", Params.pps_slice_chroma_qp_offsets_present_flag,
                        1u);
  Ok = Ok && ExpectU32 ("hevc-dxva weighted", Params.weighted_pred_flag, 1u);
  Ok = Ok && ExpectU32 ("hevc-dxva weighted bipred", Params.weighted_bipred_flag, 1u);
  Ok = Ok && ExpectU32 ("hevc-dxva transquant", Params.transquant_bypass_enabled_flag, 1u);
  Ok = Ok && ExpectU32 ("hevc-dxva tiles", Params.tiles_enabled_flag, 1u);
  Ok = Ok && ExpectU32 ("hevc-dxva wpp", Params.entropy_coding_sync_enabled_flag, 1u);
  Ok = Ok && ExpectU32 ("hevc-dxva uniform", Params.uniform_spacing_flag, 0u);
  Ok = Ok && ExpectU32 ("hevc-dxva loop tiles", Params.loop_filter_across_tiles_enabled_flag,
                        1u);
  Ok = Ok && ExpectU32 ("hevc-dxva loop slices",
                        Params.pps_loop_filter_across_slices_enabled_flag, 1u);
  Ok = Ok && ExpectU32 ("hevc-dxva deblock override",
                        Params.deblocking_filter_override_enabled_flag, 1u);
  Ok = Ok && ExpectU32 ("hevc-dxva deblock disabled",
                        Params.pps_deblocking_filter_disabled_flag, 0u);
  Ok = Ok && ExpectU32 ("hevc-dxva lists mod", Params.lists_modification_present_flag, 1u);
  Ok = Ok && ExpectU32 ("hevc-dxva slice ext",
                        Params.slice_segment_header_extension_present_flag, 1u);
  Ok = Ok && ExpectU32 ("hevc-dxva irap", Params.IrapPicFlag, 0u);
  Ok = Ok && ExpectU32 ("hevc-dxva idr", Params.IdrPicFlag, 0u);
  Ok = Ok && ExpectU32 ("hevc-dxva intra", Params.IntraPicFlag, 1u);
  Ok = Ok && ExpectI32 ("hevc-dxva cb qp", Params.pps_cb_qp_offset, -12);
  Ok = Ok && ExpectI32 ("hevc-dxva cr qp", Params.pps_cr_qp_offset, 12);
  Ok = Ok && ExpectU32 ("hevc-dxva tile cols", Params.num_tile_columns_minus1, 19u);
  Ok = Ok && ExpectU32 ("hevc-dxva tile rows", Params.num_tile_rows_minus1, 21u);
  Ok = Ok && ExpectU32 ("hevc-dxva tile col 18", Params.column_width_minus1[18], 19u);
  Ok = Ok && ExpectU32 ("hevc-dxva tile row 20", Params.row_height_minus1[20], 21u);
  Ok = Ok && ExpectU32 ("hevc-dxva diff qp", Params.diff_cu_qp_delta_depth, 2u);
  Ok = Ok && ExpectI32 ("hevc-dxva beta", Params.pps_beta_offset_div2, 6);
  Ok = Ok && ExpectI32 ("hevc-dxva tc", Params.pps_tc_offset_div2, -6);
  Ok = Ok && ExpectU32 ("hevc-dxva merge level", Params.log2_parallel_merge_level_minus2, 2u);
  Ok = Ok && ExpectI32 ("hevc-dxva poc", Params.CurrPicOrderCntVal, -1000000);
  Ok = Ok && ExpectU32 ("hevc-dxva ref 0 surface", Params.RefPicList[0].Index7Bits, 4u);
  Ok = Ok && ExpectU32 ("hevc-dxva ref 0 lt", Params.RefPicList[0].AssociatedFlag, 0u);
  Ok = Ok && ExpectI32 ("hevc-dxva ref 0 poc", Params.PicOrderCntValList[0], -1);
  Ok = Ok && ExpectU32 ("hevc-dxva ref 1 surface", Params.RefPicList[1].Index7Bits, 5u);
  Ok = Ok && ExpectU32 ("hevc-dxva ref 1 lt", Params.RefPicList[1].AssociatedFlag, 1u);
  Ok = Ok && ExpectI32 ("hevc-dxva ref 1 poc", Params.PicOrderCntValList[1], -3);
  Ok = Ok && ExpectU32 ("hevc-dxva ref 2 unused", Params.RefPicList[2].bPicEntry, 0xFFu);
  Ok = Ok && ExpectU32 ("hevc-dxva ref 14 unused", Params.RefPicList[14].bPicEntry, 0xFFu);
  Ok = Ok && ExpectU32 ("hevc-dxva set before", Params.RefPicSetStCurrBefore[0], 0u);
  Ok = Ok && ExpectU32 ("hevc-dxva set after", Params.RefPicSetStCurrAfter[0], 1u);
  Ok = Ok && ExpectU32 ("hevc-dxva set before 1", Params.RefPicSetStCurrBefore[1], 0xFFu);
  Ok = Ok && ExpectU32 ("hevc-dxva set lt", Params.RefPicSetLtCurr[0], 0xFFu);
  Ok = Ok && ExpectU32 ("hevc-dxva reserved 5", Params.ReservedBits5, 0u);
  Ok = Ok && ExpectU32 ("hevc-dxva reserved 7", Params.ReservedBits7, 0u);
  Ok = Ok && ExpectU32 ("hevc-dxva feedback", Params.StatusReportFeedbackNumber, 0x12345678u);
  Ok = Ok && ExpectU32 ("hevc-dxva check",
                        (uint32_t)HphePicParamsCheck (&Params, &Err), 0u);

  /* 显式且预测时 ucNumDeltaPocsOfRefRpsIdx 与 wNumBitsForShortTermRPSInSlice 有值。 */
  Sl.ShortTermRefPicSetSpsFlag = 0u;
  Sl.InterRefPicSetPredictionFlag = 1u;
  Sl.NumDeltaRef = 3u;
  Sl.StRpsBits = 11u;
  Ok = Ok && ExpectU32 ("hevc-dxva fill predicted",
                        (uint32_t)HpheFillPicParams (&Sps, &Pps, &Sl, 6u, &Set, -1000000,
                                                     1u, &Params, &Err), 0u);
  Ok = Ok && ExpectU32 ("hevc-dxva predicted delta", Params.ucNumDeltaPocsOfRefRpsIdx, 3u);
  Ok = Ok && ExpectU32 ("hevc-dxva predicted bits", Params.wNumBitsForShortTermRPSInSlice, 11u);

  /* Qmatrix：PPS 带表时用 PPS 的，否则用缺省表。 */
  HpheFillQmatrix (&Sps, &Pps, &Qmatrix);
  Ok = Ok && ExpectU32 ("hevc-dxva qmatrix default 4x4", Qmatrix.ucScalingLists0[0][0], 16u);
  Ok = Ok && ExpectU32 ("hevc-dxva qmatrix default 8x8", Qmatrix.ucScalingLists1[0][10], 17u);
  Ok = Ok && ExpectU32 ("hevc-dxva qmatrix dc 16", Qmatrix.ucScalingListDCCoefSizeID2[0], 16u);
  Pps.PpsScalingListPresent = 1u;
  memset (&Pps.PpsScaling, 0, sizeof (Pps.PpsScaling));
  Pps.PpsScaling.List4x4[0][0] = 9u;
  Pps.PpsScaling.Dc16x16[0] = 7u;
  HpheFillQmatrix (&Sps, &Pps, &Qmatrix);
  Ok = Ok && ExpectU32 ("hevc-dxva qmatrix pps 4x4", Qmatrix.ucScalingLists0[0][0], 9u);
  Ok = Ok && ExpectU32 ("hevc-dxva qmatrix pps dc", Qmatrix.ucScalingListDCCoefSizeID2[0], 7u);
  Sps.ScalingListEnabled = 0u;
  Pps.PpsScalingListPresent = 0u;
  HpheFillQmatrix (&Sps, &Pps, &Qmatrix);
  Ok = Ok && ExpectU32 ("hevc-dxva qmatrix none 4x4", Qmatrix.ucScalingLists0[0][0], 0u);

  /* SDK 的边界：色度取样 0～3、位深 0/2/4 与不同、集合个数 0/64 与 0/32、tile 的上限。 */
  HtHevcDefaults (&Sps, &Pps);
  memset (&Sl, 0, sizeof (Sl));
  Sl.ShortTermRefPicSetSpsFlag = 1u;
  HpheRefSetClear (&Set);
  for (I = 0u; I < 4u; I++) {
    Sps.ChromaFormatIdc = I;
    Sps.SeparateColourPlaneFlag = (I == 3u) ? 1u : 0u;
    HpheFillPicParams (&Sps, &Pps, &Sl, 0u, &Set, 0, 1u, &Params, &Err);
    Ok = Ok && ExpectU32 ("hevc-dxva chroma 0..3", Params.chroma_format_idc, I);
    Ok = Ok && ExpectU32 ("hevc-dxva separate plane 0..1",
                          Params.separate_colour_plane_flag, (I == 3u) ? 1u : 0u);
    Ok = Ok && ExpectU32 ("hevc-dxva chroma 0..3 check",
                          (uint32_t)HphePicParamsCheck (&Params, &Err), 0u);
  }
  Sps.ChromaFormatIdc = 1u;
  Sps.BitDepthLumaMinus8 = 0u;
  Sps.BitDepthChromaMinus8 = 0u;
  HpheFillPicParams (&Sps, &Pps, &Sl, 0u, &Set, 0, 2u, &Params, &Err);
  Ok = Ok && ExpectU32 ("hevc-dxva depth 0 check",
                        (uint32_t)HphePicParamsCheck (&Params, &Err), 0u);
  Sps.BitDepthLumaMinus8 = 2u;
  Sps.BitDepthChromaMinus8 = 2u;
  HpheFillPicParams (&Sps, &Pps, &Sl, 0u, &Set, 0, 3u, &Params, &Err);
  Ok = Ok && ExpectU32 ("hevc-dxva depth 2 check",
                        (uint32_t)HphePicParamsCheck (&Params, &Err), 0u);
  Params.bit_depth_luma_minus8 = 4u;
  Params.bit_depth_chroma_minus8 = 4u;
  Ok = Ok && ExpectU32 ("hevc-dxva depth 4 rejected",
                        (uint32_t)HphePicParamsCheck (&Params, &Err),
                        (uint32_t)HPHE_ERR_UNSUPPORTED);
  Ok = Ok && ExpectErr ("hevc-dxva depth 4 reason", &Err, HPHE_ERR_UNSUPPORTED,
                        "bit_depth_luma_minus8", 4u);
  Params.bit_depth_luma_minus8 = 0u;
  Params.bit_depth_chroma_minus8 = 2u;
  Ok = Ok && ExpectU32 ("hevc-dxva depth differ rejected",
                        (uint32_t)HphePicParamsCheck (&Params, &Err),
                        (uint32_t)HPHE_ERR_UNSUPPORTED);
  Ok = Ok && ExpectErr ("hevc-dxva depth differ reason", &Err, HPHE_ERR_UNSUPPORTED,
                        "bit_depth_chroma_minus8", 2u);

  Params.bit_depth_luma_minus8 = 0u;
  Params.bit_depth_chroma_minus8 = 0u;
  Params.num_short_term_ref_pic_sets = 64u;
  Params.num_long_term_ref_pics_sps = 32u;
  Params.num_tile_columns_minus1 = 19u;
  Params.num_tile_rows_minus1 = 21u;
  Params.CurrPicOrderCntVal = -2147483647 - 1;
  Params.PicOrderCntValList[0] = 2147483647;
  Params.ReservedBits1 = 1u;
  Params.ReservedBits2 = 0xFFFFu;
  Params.ReservedBits3 = 0x1Fu;
  Params.ReservedBits4 = 0x1FFFu;
  Params.ReservedBits5 = 1u;
  Params.ReservedBits6 = 0xFFFFu;
  Params.ReservedBits7 = 0xFFFFu;
  Params.StatusReportFeedbackNumber = 0u;
  Ok = Ok && ExpectU32 ("hevc-dxva boundaries",
                        (uint32_t)HphePicParamsCheck (&Params, &Err), 0u);
  Params.num_short_term_ref_pic_sets = 65u;
  Ok = Ok && ExpectU32 ("hevc-dxva short sets 65",
                        (uint32_t)HphePicParamsCheck (&Params, &Err),
                        (uint32_t)HPHE_ERR_RANGE);
  Ok = Ok && ExpectErr ("hevc-dxva short sets 65 reason", &Err, HPHE_ERR_RANGE,
                        "num_short_term_ref_pic_sets", 65u);
  Params.num_short_term_ref_pic_sets = 0u;
  Params.num_long_term_ref_pics_sps = 33u;
  Ok = Ok && ExpectU32 ("hevc-dxva long sets 33",
                        (uint32_t)HphePicParamsCheck (&Params, &Err),
                        (uint32_t)HPHE_ERR_RANGE);
  Ok = Ok && ExpectErr ("hevc-dxva long sets 33 reason", &Err, HPHE_ERR_RANGE,
                        "num_long_term_ref_pics_sps", 33u);
  Params.num_long_term_ref_pics_sps = 0u;
  Params.num_tile_columns_minus1 = 20u;
  Ok = Ok && ExpectU32 ("hevc-dxva tile cols 20",
                        (uint32_t)HphePicParamsCheck (&Params, &Err),
                        (uint32_t)HPHE_ERR_RANGE);
  Params.num_tile_columns_minus1 = 0u;
  Params.num_tile_rows_minus1 = 22u;
  Ok = Ok && ExpectU32 ("hevc-dxva tile rows 22",
                        (uint32_t)HphePicParamsCheck (&Params, &Err),
                        (uint32_t)HPHE_ERR_RANGE);
  Params.num_tile_rows_minus1 = 0u;

  /* CurrPic 与 RefPicList 的无效项、RefPicSet 全 0xFF 与指向无效项。 */
  Params.CurrPic.bPicEntry = 0xFFu;
  Ok = Ok && ExpectU32 ("hevc-dxva curr 0xFF",
                        (uint32_t)HphePicParamsCheck (&Params, &Err),
                        (uint32_t)HPHE_ERR_STATE);
  Ok = Ok && ExpectErr ("hevc-dxva curr 0xFF reason", &Err, HPHE_ERR_STATE,
                        "CurrPic.bPicEntry", 0xFFu);
  Params.CurrPic.bPicEntry = 0x7Fu;
  Ok = Ok && ExpectU32 ("hevc-dxva curr 0x7F",
                        (uint32_t)HphePicParamsCheck (&Params, &Err),
                        (uint32_t)HPHE_ERR_STATE);
  Params.CurrPic.bPicEntry = 16u;
  Ok = Ok && ExpectU32 ("hevc-dxva curr last",
                        (uint32_t)HphePicParamsCheck (&Params, &Err), 0u);
  Params.CurrPic.bPicEntry = 17u;
  Ok = Ok && ExpectU32 ("hevc-dxva curr over pool",
                        (uint32_t)HphePicParamsCheck (&Params, &Err),
                        (uint32_t)HPHE_ERR_RANGE);
  Params.CurrPic.bPicEntry = 0u;
  for (I = 0u; I < HPHE_MAX_REF_LIST; I++) {
    Params.RefPicList[I].bPicEntry = 0xFFu;
  }
  for (I = 0u; I < HPHE_RPS_LIST; I++) {
    Params.RefPicSetStCurrBefore[I] = 0xFFu;
    Params.RefPicSetStCurrAfter[I] = 0xFFu;
    Params.RefPicSetLtCurr[I] = 0xFFu;
  }
  Ok = Ok && ExpectU32 ("hevc-dxva all ff",
                        (uint32_t)HphePicParamsCheck (&Params, &Err), 0u);
  Params.RefPicList[0].bPicEntry = 0x7Fu;
  Ok = Ok && ExpectU32 ("hevc-dxva ref 0x7F",
                        (uint32_t)HphePicParamsCheck (&Params, &Err),
                        (uint32_t)HPHE_ERR_SYNTAX);
  Ok = Ok && ExpectErr ("hevc-dxva ref 0x7F reason", &Err, HPHE_ERR_SYNTAX,
                        "RefPicList entry", 0x7Fu);
  Params.RefPicList[0].bPicEntry = 0xFFu;
  Params.RefPicSetStCurrBefore[0] = 3u;
  Ok = Ok && ExpectU32 ("hevc-dxva set invalid",
                        (uint32_t)HphePicParamsCheck (&Params, &Err),
                        (uint32_t)HPHE_ERR_STATE);
  Ok = Ok && ExpectErr ("hevc-dxva set invalid reason", &Err, HPHE_ERR_STATE,
                        "RefPicSetStCurrBefore", 3u);
  Params.RefPicSetStCurrBefore[0] = 0xFFu;
  Params.RefPicSetLtCurr[0] = 15u;
  Ok = Ok && ExpectU32 ("hevc-dxva set index 15",
                        (uint32_t)HphePicParamsCheck (&Params, &Err),
                        (uint32_t)HPHE_ERR_STATE);

  /* 片控制：1、2、600 项；0 项、wBadSliceChopping 1～3、空隙、重叠、片外字节。 */
  memset (SliceBuf, 0, sizeof (SliceBuf));
  SliceBuf[0].BSNALunitDataLocation = 0u;
  SliceBuf[0].SliceBytesInBuffer = 10u;
  SliceBuf[0].wBadSliceChopping = 0u;
  Ok = Ok && ExpectU32 ("hevc-dxva slice one",
                        (uint32_t)HpheSliceControlCheck (SliceBuf, 1u, 10u, &Err), 0u);
  SliceBuf[1].BSNALunitDataLocation = 10u;
  SliceBuf[1].SliceBytesInBuffer = 20u;
  SliceBuf[1].wBadSliceChopping = 0u;
  Ok = Ok && ExpectU32 ("hevc-dxva slice two",
                        (uint32_t)HpheSliceControlCheck (SliceBuf, 2u, 30u, &Err), 0u);
  SliceBuf[1].BSNALunitDataLocation = 12u; /* 空隙 */
  Ok = Ok && ExpectU32 ("hevc-dxva slice gap",
                        (uint32_t)HpheSliceControlCheck (SliceBuf, 2u, 30u, &Err),
                        (uint32_t)HPHE_ERR_SYNTAX);
  Ok = Ok && ExpectErr ("hevc-dxva slice gap reason", &Err, HPHE_ERR_SYNTAX,
                        "BSNALunitDataLocation", 12u);
  SliceBuf[1].BSNALunitDataLocation = 8u; /* 重叠 */
  Ok = Ok && ExpectU32 ("hevc-dxva slice overlap",
                        (uint32_t)HpheSliceControlCheck (SliceBuf, 2u, 30u, &Err),
                        (uint32_t)HPHE_ERR_SYNTAX);
  SliceBuf[1].BSNALunitDataLocation = 10u;
  Ok = Ok && ExpectU32 ("hevc-dxva slice outside",
                        (uint32_t)HpheSliceControlCheck (SliceBuf, 2u, 31u, &Err),
                        (uint32_t)HPHE_ERR_SYNTAX);
  SliceBuf[0].wBadSliceChopping = 1u;
  Ok = Ok && ExpectU32 ("hevc-dxva chopped 1",
                        (uint32_t)HpheSliceControlCheck (SliceBuf, 2u, 30u, &Err),
                        (uint32_t)HPHE_ERR_UNSUPPORTED);
  Ok = Ok && ExpectErr ("hevc-dxva chopped 1 reason", &Err, HPHE_ERR_UNSUPPORTED,
                        "wBadSliceChopping", 1u);
  SliceBuf[0].wBadSliceChopping = 2u;
  Ok = Ok && ExpectU32 ("hevc-dxva chopped 2",
                        (uint32_t)HpheSliceControlCheck (SliceBuf, 2u, 30u, &Err),
                        (uint32_t)HPHE_ERR_UNSUPPORTED);
  SliceBuf[0].wBadSliceChopping = 3u;
  Ok = Ok && ExpectU32 ("hevc-dxva chopped 3",
                        (uint32_t)HpheSliceControlCheck (SliceBuf, 2u, 30u, &Err),
                        (uint32_t)HPHE_ERR_UNSUPPORTED);
  SliceBuf[0].wBadSliceChopping = 0u;
  Ok = Ok && ExpectU32 ("hevc-dxva slice zero",
                        (uint32_t)HpheSliceControlCheck (SliceBuf, 0u, 30u, &Err),
                        (uint32_t)HPHE_ERR_SYNTAX);
  memset (SliceBuf, 0, sizeof (SliceBuf));
  for (I = 0u; I < 600u; I++) {
    SliceBuf[I].BSNALunitDataLocation = I * 4u;
    SliceBuf[I].SliceBytesInBuffer = 4u;
  }
  Ok = Ok && ExpectU32 ("hevc-dxva slice 600",
                        (uint32_t)HpheSliceControlCheck (SliceBuf, 600u, 2400u, &Err), 0u);

  /* 一帧的片段排进这一帧自己的缓冲：三字节起始码、首尾相接。 */
  VpgInit (&W, Buf, sizeof (Buf));
  HtBeginNal (&W, 19u, 0u, 1u);
  VpgPutBits (&W, 0x80u, 8);
  HtBeginNal (&W, 1u, 0u, 1u);
  VpgPutBits (&W, 0x40u, 8);
  HtBeginNal (&W, 1u, 0u, 1u);
  VpgPutBits (&W, 0x20u, 8);
  VpgEndNal (&W);
  Ok = Ok && ExpectU32 ("hevc-dxva split",
                        (uint32_t)HpheSplitAnnexB (Buf, W.Len, Nals, 600u, &Count, &Err), 0u);
  Ok = Ok && ExpectU32 ("hevc-dxva split count", Count, 3u);
  Ok = Ok && ExpectU32 ("hevc-dxva pack",
                        (uint32_t)HphePackSlices (Buf, W.Len, Nals, Count, Frame, sizeof (Frame),
                                                  SliceBuf, 600u, &Bytes, &Err), 0u);
  Ok = Ok && ExpectU32 ("hevc-dxva pack bytes", (uint32_t)Bytes, 18u);
  Ok = Ok && ExpectU32 ("hevc-dxva pack first start", Frame[0], 0u);
  Ok = Ok && ExpectU32 ("hevc-dxva pack first marker", Frame[2], 1u);
  Ok = Ok && ExpectU32 ("hevc-dxva pack first header", Frame[3],
                        (uint32_t)Buf[Nals[0].Header]);
  Ok = Ok && ExpectU32 ("hevc-dxva pack slice 0 at", SliceBuf[0].BSNALunitDataLocation, 0u);
  Ok = Ok && ExpectU32 ("hevc-dxva pack slice 0 bytes", SliceBuf[0].SliceBytesInBuffer, 6u);
  Ok = Ok && ExpectU32 ("hevc-dxva pack slice 1 at", SliceBuf[1].BSNALunitDataLocation, 6u);
  Ok = Ok && ExpectU32 ("hevc-dxva pack slice 2 at", SliceBuf[2].BSNALunitDataLocation, 12u);
  Ok = Ok && ExpectU32 ("hevc-dxva pack control",
                        (uint32_t)HpheSliceControlCheck (SliceBuf, Count, Bytes, &Err), 0u);
  Nals[1].StartCode = Nals[0].End + 1u; /* 空隙 */
  Ok = Ok && ExpectU32 ("hevc-dxva pack gap",
                        (uint32_t)HphePackSlices (Buf, W.Len, Nals, Count, Frame, sizeof (Frame),
                                                  SliceBuf, 600u, &Bytes, &Err),
                        (uint32_t)HPHE_ERR_SYNTAX);
  Ok = Ok && ExpectErr ("hevc-dxva pack gap reason", &Err, HPHE_ERR_SYNTAX,
                        "gap between slices", (uint32_t)(Nals[0].End + 1u));
  Nals[1].StartCode = Nals[0].End - 1u; /* 重叠 */
  Ok = Ok && ExpectU32 ("hevc-dxva pack overlap",
                        (uint32_t)HphePackSlices (Buf, W.Len, Nals, Count, Frame, sizeof (Frame),
                                                  SliceBuf, 600u, &Bytes, &Err),
                        (uint32_t)HPHE_ERR_SYNTAX);
  Ok = Ok && ExpectErr ("hevc-dxva pack overlap reason", &Err, HPHE_ERR_SYNTAX,
                        "overlap between slices", (uint32_t)(Nals[0].End - 1u));
  Expect ("hevc-dxva", Ok);
}

/*
 * 手拼的 IDR、P、B 三帧连续解：同一 SPS/PPS、同一个 DPB 与表面池，逐帧走
 * HphePocDerive、HpheRpsDerive、HpheSurfaceAlloc、HpheFillPicParams 与
 * HphePicParamsCheck，核对 CurrPic、RefPicList、三个集合、POC 表、表面号与尺寸。
 * 解码顺序是 IDR（POC 0）、P（POC 2）、B（POC 1）；B 的前后两个参考分别是 POC 0 与 2。
 */
static void
TestHevcSequence (void)
{
  static uint8_t Buf[1024];
  static uint8_t Rbsp[1024];
  HPHE_SPS      Sps;
  HPHE_PPS      Pps;
  HPHE_SLICE    Sl;
  HPHE_DPB      Dpb;
  HPHE_SURFACES Surf;
  HPHE_POC_STATE PocState;
  HPHE_REF_SET  Set;
  HPHE_ERR      Err;
  DXVA_PicParams_HEVC Params;
  VPG_WRITER    W;
  uint32_t      Frame;
  uint32_t      Bits;
  uint32_t      Surface = 0u;
  uint32_t      Rc;
  int32_t       Poc = 0;
  int           Ok = 1;

  g_why[0] = '\0';
  HtHevcDefaults (&Sps, &Pps);
  Sps.NumShortTermRps = 0u;
  Sps.TemporalMvpEnabled = 0u;
  HpheDpbClear (&Dpb);
  HpheSurfacesClear (&Surf);
  memset (&PocState, 0, sizeof (PocState));

  for (Frame = 0u; Frame < 3u; Frame++) {
    uint32_t Type = (Frame == 0u) ? 19u : 1u;
    uint32_t SliceType = (Frame == 0u) ? 2u : ((Frame == 1u) ? 1u : 0u);

    VpgInit (&W, Buf, sizeof (Buf));
    HtBeginNal (&W, Type, 0u, 1u);
    VpgPutBits (&W, 1u, 1);
    if (Frame == 0u) {
      VpgPutBits (&W, 1u, 1);   /* no_output_of_prior_pics_flag */
    }
    VpgPutUe (&W, 0u);
    VpgPutUe (&W, SliceType);
    Bits = 0u;
    if (Frame > 0u) {
      VpgPutBits (&W, (Frame == 1u) ? 2u : 1u, 8);   /* slice_pic_order_cnt_lsb */
      VpgPutBits (&W, 0u, 1);                        /* short_term_ref_pic_set_sps_flag */
      VpgPutUe (&W, 1u);                             /* num_negative_pics */
      VpgPutUe (&W, (Frame == 1u) ? 0u : 1u);        /* num_positive_pics */
      VpgPutUe (&W, (Frame == 1u) ? 1u : 0u);        /* delta_poc_s0_minus1 */
      VpgPutBits (&W, 1u, 1);
      if (Frame == 1u) {
        Bits = HtUeBits (1u) + HtUeBits (0u) + HtUeBits (1u) + 1u;
      } else {
        VpgPutUe (&W, 0u);                           /* delta_poc_s1_minus1 */
        VpgPutBits (&W, 1u, 1);
        Bits = HtUeBits (1u) + HtUeBits (1u) + HtUeBits (0u) + 1u +
            HtUeBits (0u) + 1u;
      }
    }
    VpgTrailingBits (&W);
    VpgEndNal (&W);
    Rc = (uint32_t)HpheSliceParse (Buf + 4u, W.Len - 4u, Rbsp, sizeof (Rbsp), &Sps, &Pps,
                                   0u, Bits, &Sl, &Err);
    Ok = Ok && ExpectU32 ("hevc-seq slice parse", Rc, 0u);
    Ok = Ok && ExpectU32 ("hevc-seq slice type", Sl.SliceType, SliceType);
    Ok = Ok && ExpectU32 ("hevc-seq surface alloc",
                          (uint32_t)HpheSurfaceAlloc (&Surf, &Dpb, &Surface, &Err), 0u);
    Ok = Ok && ExpectU32 ("hevc-seq poc",
                          (uint32_t)HphePocDerive (&Sps, &Sl, &PocState, &Poc, &Err), 0u);
    Ok = Ok && ExpectU32 ("hevc-seq rps",
                          (uint32_t)HpheRpsDerive (&Sps, &Sl, Poc, &Dpb, &Set, &Err), 0u);
    Ok = Ok && ExpectU32 ("hevc-seq fill",
                          (uint32_t)HpheFillPicParams (&Sps, &Pps, &Sl, Surface, &Set, Poc,
                                                       Frame + 1u, &Params, &Err), 0u);
    Ok = Ok && ExpectU32 ("hevc-seq check",
                          (uint32_t)HphePicParamsCheck (&Params, &Err), 0u);
    Ok = Ok && ExpectU32 ("hevc-seq curr pic", Params.CurrPic.bPicEntry, Surface);
    Ok = Ok && ExpectU32 ("hevc-seq curr surface", Surface, Frame);
    Ok = Ok && ExpectU32 ("hevc-seq width", Params.PicWidthInMinCbsY, 40u);
    Ok = Ok && ExpectU32 ("hevc-seq height", Params.PicHeightInMinCbsY, 30u);
    Ok = Ok && ExpectI32 ("hevc-seq poc value", Params.CurrPicOrderCntVal, Poc);
    Ok = Ok && ExpectU32 ("hevc-seq feedback", Params.StatusReportFeedbackNumber, Frame + 1u);

    if (Frame == 0u) {
      Ok = Ok && ExpectI32 ("hevc-seq idr poc", Poc, 0);
      Ok = Ok && ExpectU32 ("hevc-seq idr ref list", Set.RefListCount, 0u);
      Ok = Ok && ExpectU32 ("hevc-seq idr before", Params.RefPicSetStCurrBefore[0], 0xFFu);
      Ok = Ok && ExpectU32 ("hevc-seq idr after", Params.RefPicSetStCurrAfter[0], 0xFFu);
      Ok = Ok && ExpectU32 ("hevc-seq idr lt", Params.RefPicSetLtCurr[0], 0xFFu);
      Ok = Ok && ExpectU32 ("hevc-seq idr ref 0", Params.RefPicList[0].bPicEntry, 0xFFu);
    } else if (Frame == 1u) {
      Ok = Ok && ExpectI32 ("hevc-seq p poc", Poc, 2);
      Ok = Ok && ExpectU32 ("hevc-seq p ref list", Set.RefListCount, 1u);
      Ok = Ok && ExpectU32 ("hevc-seq p before", Params.RefPicSetStCurrBefore[0], 0u);
      Ok = Ok && ExpectU32 ("hevc-seq p before 1", Params.RefPicSetStCurrBefore[1], 0xFFu);
      Ok = Ok && ExpectU32 ("hevc-seq p after", Params.RefPicSetStCurrAfter[0], 0xFFu);
      Ok = Ok && ExpectU32 ("hevc-seq p ref surface", Params.RefPicList[0].Index7Bits, 0u);
      Ok = Ok && ExpectI32 ("hevc-seq p ref poc", Params.PicOrderCntValList[0], 0);
      Ok = Ok && ExpectU32 ("hevc-seq p unused ref", Params.RefPicList[1].bPicEntry, 0xFFu);
    } else {
      Ok = Ok && ExpectI32 ("hevc-seq b poc", Poc, 1);
      Ok = Ok && ExpectU32 ("hevc-seq b ref list", Set.RefListCount, 2u);
      Ok = Ok && ExpectU32 ("hevc-seq b before", Params.RefPicSetStCurrBefore[0], 0u);
      Ok = Ok && ExpectU32 ("hevc-seq b after", Params.RefPicSetStCurrAfter[0], 1u);
      Ok = Ok && ExpectU32 ("hevc-seq b ref 0 surface", Params.RefPicList[0].Index7Bits, 0u);
      Ok = Ok && ExpectU32 ("hevc-seq b ref 1 surface", Params.RefPicList[1].Index7Bits, 1u);
      Ok = Ok && ExpectI32 ("hevc-seq b ref 0 poc", Params.PicOrderCntValList[0], 0);
      Ok = Ok && ExpectI32 ("hevc-seq b ref 1 poc", Params.PicOrderCntValList[1], 2);
      Ok = Ok && ExpectU32 ("hevc-seq b ref 2 unused", Params.RefPicList[2].bPicEntry, 0xFFu);
      Ok = Ok && ExpectU32 ("hevc-seq b lt", Params.RefPicSetLtCurr[0], 0xFFu);
    }
    (void)HpheDpbAdd (&Dpb, Surface, Poc, 0u, &Err);
    HphePocUpdate (&PocState, &Sl, Poc);
  }
  Ok = Ok && ExpectU32 ("hevc-seq dpb count", Dpb.Count, 3u);
  Expect ("hevc-sequence", Ok);
}

/*
 * 片头里的防竞争字节：显式空集合的 P 片，之后塞进 00 00 03 00 的原始字节。
 * HpheSliceParse 去掉 03 之后，片头的字段与参考集位数不变；同一段原始字节里找得到
 * 00 00 03，去竞争后的 RBSP 里是 00 00 00。
 */
static void
TestHevcEscape (void)
{
  static uint8_t Buf[1024];
  static uint8_t Rbsp[1024];
  HPHE_SPS   Sps;
  HPHE_PPS   Pps;
  HPHE_SLICE Sl;
  HPHE_ERR   Err;
  VPG_WRITER W;
  size_t     RawAt = 0u;
  size_t     At = 0u;
  size_t     RbspBytes = 0u;
  int        Ok = 1;

  g_why[0] = '\0';
  HtHevcDefaults (&Sps, &Pps);
  Sps.NumShortTermRps = 0u;
  Sps.TemporalMvpEnabled = 1u;
  Pps.NumExtraSliceHeaderBits = 7u;
  VpgInit (&W, Buf, sizeof (Buf));
  HtBeginNal (&W, 1u, 0u, 1u);
  VpgPutBits (&W, 1u, 1);
  VpgPutUe (&W, 0u);
  VpgPutBits (&W, 0u, 7);
  VpgPutUe (&W, 1u);       /* P */
  VpgPutBits (&W, 0x40u, 8);
  VpgPutBits (&W, 0u, 1);  /* 显式 */
  VpgPutUe (&W, 1u);
  VpgPutUe (&W, 0u);
  VpgPutUe (&W, 0u);       /* -1 */
  VpgPutBits (&W, 1u, 1);
  VpgPutBits (&W, 0u, 1);  /* slice_temporal_mvp_enabled_flag */
  VpgAlignmentZeros (&W);
  RawAt = W.Len;
  VpgStore (&W, 0u);
  VpgStore (&W, 0u);
  VpgStore (&W, 0x03u);
  VpgStore (&W, 0u);
  VpgEndNal (&W);
  Ok = Ok && ExpectU32 ("hevc-escape parse",
                        (uint32_t)HpheSliceParse (Buf + 4u, W.Len - 4u, Rbsp, sizeof (Rbsp),
                                                  &Sps, &Pps, 0u, 6u, &Sl, &Err), 0u);
  Ok = Ok && ExpectU32 ("hevc-escape type", Sl.SliceType, HPHE_SLICE_P);
  Ok = Ok && ExpectU32 ("hevc-escape poc", Sl.SlicePicOrderCntLsb, 0x40u);
  Ok = Ok && ExpectU32 ("hevc-escape sps flag", Sl.ShortTermRefPicSetSpsFlag, 0u);
  Ok = Ok && ExpectU32 ("hevc-escape negative", Sl.ShortTermRps.NumNegative, 1u);
  Ok = Ok && ExpectI32 ("hevc-escape s0", Sl.ShortTermRps.DeltaPocS0[0], -1);
  Ok = Ok && ExpectU32 ("hevc-escape used", Sl.ShortTermRps.UsedS0[0], 1u);
  Ok = Ok && ExpectU32 ("hevc-escape bits", Sl.StRpsBits, 6u);
  Ok = Ok && ExpectU32 ("hevc-escape raw 00 00 03",
                        (uint32_t)HtFindBytes (Buf, W.Len, (const uint8_t[4]){ 0u, 0u, 3u, 0u },
                                               4u, &At), 1u);
  Ok = Ok && ExpectU32 ("hevc-escape raw at", (uint32_t)At, (uint32_t)RawAt);
  Ok = Ok && ExpectU32 ("hevc-escape unescape",
                        (uint32_t)HpheUnescape (Buf + 6u, W.Len - 6u, Rbsp, sizeof (Rbsp),
                                                &RbspBytes, &Err), 0u);
  Ok = Ok && ExpectU32 ("hevc-escape rbsp 00 00 00",
                        Rbsp[RawAt - 6u], 0u);
  Ok = Ok && ExpectU32 ("hevc-escape rbsp 00 00 00 1", Rbsp[RawAt - 5u], 0u);
  Ok = Ok && ExpectU32 ("hevc-escape rbsp 00 00 00 2", Rbsp[RawAt - 4u], 0u);
  Ok = Ok && ExpectU32 ("hevc-escape rbsp no 03",
                        (uint32_t)HtFindBytes (Rbsp, RbspBytes,
                                               (const uint8_t[3]){ 0u, 0u, 3u }, 3u, NULL), 0u);
  Expect ("hevc-escape", Ok);
}

/*
 * 片控制：NAL 表里夹带 VPS、SPS、PPS、AUD 与 SEI 时拒绝；只给这一帧的片段时，
 * 输出只含这些片段（三字节起始码开头、首尾相接），不含参数集。
 */
static void
TestHevcPack (void)
{
  static uint8_t Buf[1024];
  static uint8_t Frame[1024];
  static HPHE_NAL Nals[12];
  static DXVA_Slice_HEVC_Short Slices[2];
  HPHE_ERR  Err;
  VPG_WRITER W;
  uint32_t Count = 0u;
  uint32_t I;
  uint32_t Last;
  size_t   Bytes = 0u;
  int      Ok = 1;

  g_why[0] = '\0';
  VpgInit (&W, Buf, sizeof (Buf));
  HtBeginNal (&W, 32u, 0u, 1u);
  VpgPutBits (&W, 0x80u, 8);
  HtBeginNal (&W, 33u, 0u, 1u);
  VpgPutBits (&W, 0x80u, 8);
  HtBeginNal (&W, 34u, 0u, 1u);
  VpgPutBits (&W, 0x80u, 8);
  HtBeginNal (&W, 35u, 0u, 1u);
  VpgPutBits (&W, 0x80u, 8);
  HtBeginNal (&W, 39u, 0u, 1u);
  VpgPutBits (&W, 0x80u, 8);
  HtBeginNal (&W, 19u, 0u, 1u);
  VpgPutBits (&W, 0x80u, 8);
  HtBeginNal (&W, 1u, 0u, 1u);
  VpgPutBits (&W, 0x40u, 8);
  HtBeginNal (&W, 1u, 0u, 1u);
  VpgPutBits (&W, 0x20u, 8);
  VpgEndNal (&W);
  Ok = Ok && ExpectU32 ("hevc-pack split",
                        (uint32_t)HpheSplitAnnexB (Buf, W.Len, Nals, 12u, &Count, &Err), 0u);
  Ok = Ok && ExpectU32 ("hevc-pack count", Count, 8u);
  for (I = 0u; I < Count; I++) {
    uint32_t Type = Nals[I].Type;

    if ((Type == 32u) || (Type == 33u) || (Type == 34u) || (Type == 35u) || (Type == 39u)) {
      Ok = Ok && ExpectU32 ("hevc-pack reject type",
                            (uint32_t)HphePackSlices (Buf, W.Len, &Nals[I], 1u, Frame,
                                                      sizeof (Frame), Slices, 2u, NULL, &Err),
                            (uint32_t)HPHE_ERR_SYNTAX);
      Ok = Ok && ExpectErr ("hevc-pack reject reason", &Err, HPHE_ERR_SYNTAX,
                            "nal_unit_type", Type);
    }
  }
  Last = Count - 1u;
  Ok = Ok && ExpectU32 ("hevc-pack last is slice", Nals[Last].Type, 1u);
  Ok = Ok && ExpectU32 ("hevc-pack one frame",
                        (uint32_t)HphePackSlices (Buf, W.Len, &Nals[Last], 1u, Frame,
                                                  sizeof (Frame), Slices, 2u, &Bytes, &Err), 0u);
  Ok = Ok && ExpectU32 ("hevc-pack one frame bytes", (uint32_t)Bytes, 6u);
  Ok = Ok && ExpectU32 ("hevc-pack one frame header", Frame[3], Buf[Nals[Last].Header]);
  Ok = Ok && ExpectU32 ("hevc-pack one frame slice bytes", Slices[0].SliceBytesInBuffer, 6u);
  Ok = Ok && ExpectU32 ("hevc-pack one frame control",
                        (uint32_t)HpheSliceControlCheck (Slices, 1u, Bytes, &Err), 0u);
  Ok = Ok && ExpectU32 ("hevc-pack not whole stream", (uint32_t)(Bytes < W.Len), 1u);
  Expect ("hevc-pack", Ok);
}

/* 单测第 2 条的其余边界：extra 位 0～7、QP 与偏移的两端、重排标志、保留位。 */
static void
TestHevcDxvaBoundary (void)
{
  static uint8_t Buf[512];
  static uint8_t Rbsp[512];
  HPHE_SPS   Sps;
  HPHE_PPS   Pps;
  HPHE_SLICE Sl;
  HPHE_REF_SET Set;
  HPHE_ERR   Err;
  DXVA_PicParams_HEVC Params;
  DXVA_PicParams_HEVC Other;
  VPG_WRITER W;
  uint32_t   I;
  uint32_t   Bits;
  uint32_t   Rc;
  int        Ok = 1;

  g_why[0] = '\0';
  HtHevcDefaults (&Sps, &Pps);
  memset (&Sl, 0, sizeof (Sl));
  HpheRefSetClear (&Set);

  /* num_extra_slice_header_bits 0～7：填进 DXVA 的字段，片头也能读掉这几位。 */
  for (I = 0u; I <= 7u; I++) {
    Sps.NumShortTermRps = 0u;
    Pps.NumExtraSliceHeaderBits = I;
    HpheFillPicParams (&Sps, &Pps, &Sl, 0u, &Set, 0, 1u, &Params, &Err);
    Ok = Ok && ExpectU32 ("hevc-bound extra bits", Params.num_extra_slice_header_bits, I);
    Ok = Ok && ExpectU32 ("hevc-bound extra bits check",
                          (uint32_t)HphePicParamsCheck (&Params, &Err), 0u);
    VpgInit (&W, Buf, sizeof (Buf));
    HtBeginNal (&W, 1u, 0u, 1u);
    VpgPutBits (&W, 1u, 1);
    VpgPutUe (&W, 0u);
    VpgPutBits (&W, 0u, I);
    VpgPutUe (&W, 1u);
    VpgPutBits (&W, 0u, 8);
    VpgPutBits (&W, 0u, 1);
    VpgPutUe (&W, 0u);
    VpgPutUe (&W, 0u);
    VpgTrailingBits (&W);
    VpgEndNal (&W);
    Rc = (uint32_t)HpheSliceParse (Buf + 4u, W.Len - 4u, Rbsp, sizeof (Rbsp), &Sps, &Pps,
                                   0u, 2u, &Sl, &Err);
    Bits = HtUeBits (1u) + HtUeBits (0u);
    Ok = Ok && ExpectU32 ("hevc-bound extra bits slice", Rc, 0u);
    Ok = Ok && ExpectU32 ("hevc-bound extra bits type", Sl.SliceType, HPHE_SLICE_P);
    Bits = HtUeBits (0u) + HtUeBits (0u);
    Ok = Ok && ExpectU32 ("hevc-bound extra bits rps bits", Sl.StRpsBits, Bits);
  }
  Pps.NumExtraSliceHeaderBits = 0u;

  /* init_qp_minus26 的两端。 */
  Pps.InitQpMinus26 = -26;
  HpheFillPicParams (&Sps, &Pps, &Sl, 0u, &Set, 0, 1u, &Params, &Err);
  Ok = Ok && ExpectI32 ("hevc-bound init qp low", Params.init_qp_minus26, -26);
  Pps.InitQpMinus26 = 25;
  HpheFillPicParams (&Sps, &Pps, &Sl, 0u, &Set, 0, 1u, &Params, &Err);
  Ok = Ok && ExpectI32 ("hevc-bound init qp high", Params.init_qp_minus26, 25);
  Ok = Ok && ExpectU32 ("hevc-bound init qp check",
                        (uint32_t)HphePicParamsCheck (&Params, &Err), 0u);

  /* pps_cb_qp_offset / pps_cr_qp_offset 与 beta / tc 的反号。 */
  Pps.CbQpOffset = 12;
  Pps.CrQpOffset = -12;
  Pps.BetaOffsetDiv2 = 6;
  Pps.TcOffsetDiv2 = -6;
  HpheFillPicParams (&Sps, &Pps, &Sl, 0u, &Set, 0, 1u, &Params, &Err);
  Ok = Ok && ExpectI32 ("hevc-bound cb qp", Params.pps_cb_qp_offset, 12);
  Ok = Ok && ExpectI32 ("hevc-bound cr qp", Params.pps_cr_qp_offset, -12);
  Ok = Ok && ExpectI32 ("hevc-bound beta", Params.pps_beta_offset_div2, 6);
  Ok = Ok && ExpectI32 ("hevc-bound tc", Params.pps_tc_offset_div2, -6);
  Pps.CbQpOffset = -12;
  Pps.CrQpOffset = 12;
  Pps.BetaOffsetDiv2 = -6;
  Pps.TcOffsetDiv2 = 6;
  HpheFillPicParams (&Sps, &Pps, &Sl, 0u, &Set, 0, 1u, &Params, &Err);
  Ok = Ok && ExpectI32 ("hevc-bound cb qp 2", Params.pps_cb_qp_offset, -12);
  Ok = Ok && ExpectI32 ("hevc-bound cr qp 2", Params.pps_cr_qp_offset, 12);
  Ok = Ok && ExpectI32 ("hevc-bound beta 2", Params.pps_beta_offset_div2, -6);
  Ok = Ok && ExpectI32 ("hevc-bound tc 2", Params.pps_tc_offset_div2, 6);

  /* NoPicReorderingFlag：sps_max_num_reorder_pics 为 0 时 1，大于 0 时 0。 */
  Sps.MaxNumReorderPics = 0u;
  HpheFillPicParams (&Sps, &Pps, &Sl, 0u, &Set, 0, 1u, &Params, &Err);
  Ok = Ok && ExpectU32 ("hevc-bound reorder 0", Params.NoPicReorderingFlag, 1u);
  Sps.MaxNumReorderPics = 1u;
  HpheFillPicParams (&Sps, &Pps, &Sl, 0u, &Set, 0, 1u, &Params, &Err);
  Ok = Ok && ExpectU32 ("hevc-bound reorder 1", Params.NoPicReorderingFlag, 0u);
  Sps.MaxNumReorderPics = 0u;

  /* 先写入非 0 的保留位与反馈号，填完之后保留位逐位为 0，反馈号按入参。 */
  memset (&Params, 0xFF, sizeof (Params));
  Params.StatusReportFeedbackNumber = 0xDEADBEEFu;
  Sps.NumShortTermRps = 0u;
  HpheFillPicParams (&Sps, &Pps, &Sl, 0u, &Set, 0, 0x11111111u, &Params, &Err);
  Ok = Ok && ExpectU32 ("hevc-bound reserved 1", Params.ReservedBits1, 0u);
  Ok = Ok && ExpectU32 ("hevc-bound reserved 2", Params.ReservedBits2, 0u);
  Ok = Ok && ExpectU32 ("hevc-bound reserved 3", Params.ReservedBits3, 0u);
  Ok = Ok && ExpectU32 ("hevc-bound reserved 4", Params.ReservedBits4, 0u);
  Ok = Ok && ExpectU32 ("hevc-bound reserved 5", Params.ReservedBits5, 0u);
  Ok = Ok && ExpectU32 ("hevc-bound reserved 6", Params.ReservedBits6, 0u);
  Ok = Ok && ExpectU32 ("hevc-bound reserved 7", Params.ReservedBits7, 0u);
  Ok = Ok && ExpectU32 ("hevc-bound feedback set", Params.StatusReportFeedbackNumber,
                        0x11111111u);
  Other = Params;
  HpheFillPicParams (&Sps, &Pps, &Sl, 0u, &Set, 0, 0u, &Other, &Err);
  Ok = Ok && ExpectU32 ("hevc-bound feedback zero", Other.StatusReportFeedbackNumber, 0u);
  Other.StatusReportFeedbackNumber = Params.StatusReportFeedbackNumber;
  Ok = Ok && ExpectU32 ("hevc-bound feedback only",
                        (uint32_t)(memcmp (&Other, &Params, sizeof (Params)) == 0), 1u);
  Expect ("hevc-dxva-boundary", Ok);
}

/* HEVC 向量：每一段都能被探针的 NAL/SPS/PPS 解析与片头/DXVA 解析读出来，帧数与
 * 参照条数一致，片表与这一帧自己的码流逐字节相同。 */
static void
TestHevcVectors (void)
{
  uint32_t S;

  for (S = 0u; S < VDVH_SEGMENT_COUNT; S++) {
    const VDVH_SEGMENT *Seg = &k_vdvh_segments[S];
    HPHE_NAL Params[16];
    HPHE_NAL Nals[HPHE_MAX_SLICES];
    uint32_t ParamCount = 0u;
    uint32_t SpsIndex = 0u;
    uint32_t PpsIndex = 0u;
    uint32_t NalCount = 0u;
    HPHE_SPS Sps;
    HPHE_PPS Pps;
    HPHE_ERR Err;
    uint8_t *Rbsp;
    uint8_t *Packed;
    DXVA_Slice_HEVC_Short Slices[HPHE_MAX_SLICES];
    HPHE_POC_STATE PocState;
    int Ok = 1;
    uint32_t F;
    size_t RbspCap = 0u;

    memset (&Sps, 0, sizeof (Sps));
    memset (&Pps, 0, sizeof (Pps));
    memset (&Err, 0, sizeof (Err));
    memset (&PocState, 0, sizeof (PocState));
    for (F = 0u; F < Seg->FrameCount; F++) {
      if (Seg->Frames[F].Bytes > RbspCap) {
        RbspCap = Seg->Frames[F].Bytes;
      }
    }
    if (Seg->ParamsBytes > RbspCap) {
      RbspCap = Seg->ParamsBytes;
    }
    Rbsp = (uint8_t *)malloc (RbspCap + 16u);
    Packed = (uint8_t *)malloc (RbspCap * 2u + 16u);
    if ((Rbsp == NULL) || (Packed == NULL)) {
      Why ("hevc-vectors: out of memory");
      Expect ("hevc-vectors-alloc", 0);
      free (Rbsp);
      free (Packed);
      continue;
    }
    Ok = Ok && ExpectU32 ("hevc-vectors params split",
                          (uint32_t)HpheSplitAnnexB (Seg->Params, Seg->ParamsBytes, Params, 16u,
                                                     &ParamCount, &Err), (uint32_t)HPHE_OK);
    Ok = Ok && ExpectU32 ("hevc-vectors params", ParamCount >= 2u, 1u);
    Ok = Ok && ExpectU32 ("hevc-vectors param sets",
                          (uint32_t)HpheFindParamSet (Params, ParamCount, &SpsIndex, &PpsIndex),
                          1u);
    Ok = Ok && ExpectU32 ("hevc-vectors sps parse",
                          (uint32_t)HpheParseSpsNal (Seg->Params + Params[SpsIndex].Header,
                                                     Params[SpsIndex].End - Params[SpsIndex].Header,
                                                     Rbsp, RbspCap + 16u, &Sps, &Err),
                          (uint32_t)HPHE_OK);
    Ok = Ok && ExpectU32 ("hevc-vectors pps parse",
                          (uint32_t)HpheParsePpsNal (Seg->Params + Params[PpsIndex].Header,
                                                     Params[PpsIndex].End - Params[PpsIndex].Header,
                                                     Rbsp, RbspCap + 16u, &Pps, &Err),
                          (uint32_t)HPHE_OK);
    Ok = Ok && ExpectU32 ("hevc-vectors profile", Sps.ProfileIdc, Seg->ProfileIdc);
    Ok = Ok && ExpectU32 ("hevc-vectors bit depth", 8u + Sps.BitDepthLumaMinus8,
                          Seg->BitDepth);
    Ok = Ok && ExpectU32 ("hevc-vectors coded width", Sps.Width, Seg->CodedWidth);
    Ok = Ok && ExpectU32 ("hevc-vectors coded height", Sps.Height, Seg->CodedHeight);
    Ok = Ok && ExpectU32 ("hevc-vectors width",
                          Sps.Width - (Sps.ConfWinLeftOffset + Sps.ConfWinRightOffset) * 2u,
                          Seg->Width);
    Ok = Ok && ExpectU32 ("hevc-vectors height",
                          Sps.Height - (Sps.ConfWinTopOffset + Sps.ConfWinBottomOffset) * 2u,
                          Seg->Height);
    Ok = Ok && ExpectU32 ("hevc-vectors ctb", Seg->CtbLog2,
                          Sps.Log2MinLumaCbSizeMinus3 + 3u + Sps.Log2DiffMaxMinLumaCbSize);
    Ok = Ok && ExpectU32 ("hevc-vectors short rps", Seg->NumShortTermRps,
                          Sps.NumShortTermRps);
    Ok = Ok && ExpectU32 ("hevc-vectors scaling", Seg->ScalingListEnabled,
                          (HpheScalingSelect (&Sps, &Pps, NULL) != NULL) ? 1u : 0u);
    Ok = Ok && ExpectU32 ("hevc-vectors tiles", Seg->TilesEnabled, Pps.TilesEnabled);
    Ok = Ok && ExpectU32 ("hevc-vectors wpp", Seg->WppEnabled, Pps.EntropyCodingSyncEnabled);
    Ok = Ok && ExpectU32 ("hevc-vectors frame count", Seg->FrameCount, Seg->DisplayCount);
    for (F = 0u; (F < Seg->FrameCount) && (Ok != 0); F++) {
      const VDVH_FRAME *Fr = &Seg->Frames[F];
      DXVA_PicParams_HEVC Pp;
      HPHE_SLICE Slice;
      uint32_t N;
      uint32_t C;
      uint32_t SliceBits;
      size_t PackedBytes = 0u;

      memcpy (&Pp, Fr->PicParams, sizeof (Pp));
      SliceBits = Pp.wNumBitsForShortTermRPSInSlice;
      if (Fr->UsesSpsRpsIndex != 0u) {
        /* 用 SPS 下标时位数是下标本身的位数（与短参考集位数口径一致）。 */
        SliceBits = HpheCeilLog2 (Sps.NumShortTermRps);
      }
      Ok = Ok && ExpectU32 ("hevc-vectors frame pp check",
                            (uint32_t)HphePicParamsCheck (&Pp, &Err), (uint32_t)HPHE_OK);
      Ok = Ok && ExpectU32 ("hevc-vectors frame slice count",
                            (uint32_t)HpheSplitAnnexB (Fr->Data, Fr->Bytes, Nals,
                                                       HPHE_MAX_SLICES, &NalCount, &Err),
                            (uint32_t)HPHE_OK);
      Ok = Ok && ExpectU32 ("hevc-vectors frame slices", NalCount, Fr->SliceCount);
      for (N = 0u; (N < NalCount) && (Ok != 0); N++) {
        Ok = Ok && ExpectU32 ("hevc-vectors slice nal type",
                              ((Nals[N].Type <= 9u) ||
                               ((Nals[N].Type >= 16u) && (Nals[N].Type <= 21u))) ? 1u : 0u,
                              1u);
      }
      Ok = Ok && ExpectU32 ("hevc-vectors slice parse",
                            (uint32_t)HpheSliceParse (Fr->Data + Nals[0].Header,
                                                      Nals[0].End - Nals[0].Header,
                                                      Rbsp, RbspCap + 16u, &Sps, &Pps,
                                                      Pp.ucNumDeltaPocsOfRefRpsIdx,
                                                      SliceBits,
                                                      &Slice, &Err),
                            (uint32_t)HPHE_OK);
      Ok = Ok && ExpectU32 ("hevc-vectors slice bits", Slice.StRpsBits, SliceBits);
      {
        int32_t Poc = 0;

        Ok = Ok && ExpectU32 ("hevc-vectors frame poc derive",
                              (uint32_t)HphePocDerive (&Sps, &Slice, &PocState, &Poc, &Err),
                              (uint32_t)HPHE_OK);
        Ok = Ok && ExpectI32 ("hevc-vectors frame poc", Poc, Fr->Poc);
        HphePocUpdate (&PocState, &Slice, Poc);
      }
      Ok = Ok && ExpectU32 ("hevc-vectors frame type", Slice.SliceType, Fr->FrameType);
      Ok = Ok && ExpectU32 ("hevc-vectors frame rps index", Slice.ShortTermRefPicSetSpsFlag,
                            Fr->UsesSpsRpsIndex);
      Ok = Ok && ExpectU32 ("hevc-vectors frame inter rps",
                            Slice.InterRefPicSetPredictionFlag, Fr->InterRpsPrediction);
      Ok = Ok && ExpectU32 ("hevc-vectors frame long term",
                            Slice.NumLongTermSps + Slice.NumLongTermPics, Fr->NumLongTermPics);
      Ok = Ok && ExpectU32 ("hevc-vectors frame display", Fr->Display, 1u);
      Ok = Ok && ExpectU32 ("hevc-vectors frame display index",
                            Seg->Display[F], Fr->DecodeIndex);
      Ok = Ok && ExpectU32 ("hevc-vectors frame pack",
                            (uint32_t)HphePackSlices (Fr->Data, Fr->Bytes, Nals, NalCount,
                                                      Packed, Fr->Bytes + (size_t)NalCount * 3u,
                                                      Slices, HPHE_MAX_SLICES, &PackedBytes,
                                                      &Err), (uint32_t)HPHE_OK);
      Ok = Ok && ExpectU32 ("hevc-vectors frame bytes", (uint32_t)PackedBytes,
                            (uint32_t)Fr->Bytes);
      Ok = Ok && ExpectU32 ("hevc-vectors frame data",
                            (uint32_t)(memcmp (Packed, Fr->Data, Fr->Bytes) == 0), 1u);
      Ok = Ok && ExpectU32 ("hevc-vectors frame slice table",
                            (uint32_t)(memcmp (Slices, Fr->Slices,
                                              NalCount * sizeof (DXVA_Slice_HEVC_Short)) == 0),
                            1u);
      for (C = 0u; (C < Fr->SliceCount) && (Ok != 0); C++) {
        Ok = Ok && ExpectU32 ("hevc-vectors slice covers stream",
                              (Slices[C].BSNALunitDataLocation + Slices[C].SliceBytesInBuffer <=
                               Fr->Bytes) ? 1u : 0u, 1u);
      }
      if (Ok == 0) {
        Why ("hevc-vectors %s: frame %u", Seg->Name, (unsigned)F);
      }
    }
    free (Rbsp);
    free (Packed);
    if (Ok == 0) {
      printf ("TEST hevc-vectors-%s FAIL  %s\n", Seg->Name, g_why);
      g_fail++;
    } else {
      printf ("TEST hevc-vectors-%s PASS\n", Seg->Name);
      g_pass++;
    }
  }
}

/* ---- 组入口 -------------------------------------------------------------------------------------------------- */

/* 本组用例，按拆分前 main 的调用次序；由 vdecprobe_test.c 的 main 调用。 */
void
VdtRunHevc (void)
{
  TestHevcNal ();
  TestHevcSpsMain ();
  TestHevcSpsMain10 ();
  TestHevcSpsBoundary ();
  TestHevcSpsRps64 ();
  TestHevcPps ();
  TestHevcScaling ();
  TestHevcReject ();
  TestHevcSlice ();
  TestHevcPoc ();
  TestHevcRps ();
  TestHevcSurface ();
  TestHevcDxva ();
  TestHevcSequence ();
  TestHevcEscape ();
  TestHevcPack ();
  TestHevcDxvaBoundary ();
  TestHevcVectors ();
}
