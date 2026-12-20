/*
 * d3d12probe_venc.h —— -venc：D3D12 视频编码（模块文档 docs\video\testing\d3d12probe-video\）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：VID-TEST-D12V
 *
 * 本文件是 d3d12probe.c 的一部分，在 d3d12probe_vdec.h 之后被包含，不单独编译。全部离屏：源图样写进
 * 内存再上传，编码出的码流在同一适配器上解码读回比对，不建窗口，不在屏幕上绘制。
 *
 * 十项：venc_h264_cqp、venc_h264_cbr、venc_hevc_cqp、venc_hevc_cbr、venc_nonref、
 * venc_h264_qpmap、venc_hevc_qpmap、venc_h264_absmap、venc_stats_h264、venc_stats_hevc
 * （表 d12v_venc_items）。后五项核对 QP 图与统计元数据：
 *   - venc_h264_qpmap、venc_hevc_qpmap：CQP 30 加 ENABLE_DELTA_QP，图左半（16×16 块列
 *     0～59）取 +10、右半取 0，10 帧 IPPP。每帧 AverageQP 应为 35（本驱动取值）；第一帧
 *     的字节数应小于同配置不带图的第一帧（先编一帧作对照）；解码回读的 PSNR 不低于按这一帧
 *     AverageQP 取的下限减 3 dB。PSNR 与字节数只在本驱动上判。
 *   - venc_h264_absmap：CQP 码率模式换成 ABSOLUTE_QP_MAP，1280×720，图全 34，10 帧。
 *     每帧 AverageQP 应为 34（本驱动取值）。
 *   - venc_stats_h264、venc_stats_hevc：CQP 26，1920×1080，10 帧。IDR 帧的
 *     IntraCodingUnitsCount 等于宏块数（H.264）、InterCodingUnitsCount 为 0（两种标准）；
 *     H.264 的 P 帧两项之和等于宏块数，SkipCodingUnitsCount 与两个运动矢量均值为 0；
 *     HEVC 的 IDR 帧 IntraCodingUnitsCount 大于 0。统计字段的单位由本驱动换算，只在本驱动
 *     上判；每帧的明细行写 AverageQP、两项计数与字节数。
 *   - 后五项要求 ENCODER_SUPPORT1 报 RATE_CONTROL_DELTA_QP_AVAILABLE（0x40）：不报时五项
 *     都打 SKIP reason=qpmap_not_reported，不判失败。
 * 每项的步骤：
 *   1. 编码区域、codec 与 profile 有没有报出（本驱动按 -expect-h264e、-expect-hevce 判，别家显卡没报时
 *      打 SKIP reason=codec_not_reported）；
 *   2. 协商一次编码配置：H.264 取这一项的标志；HEVC 依次试 d3d12probe_vcaps.h 的 d12v_hevc_sets（本驱动
 *      的一组在前，mesa 的六组在后），取第一组 IsSupported 的；再查 ENCODER_SUPPORT1（这一项的尺寸、
 *      码率控制、GOP 与 FULL_FRAME），不给 GENERAL_SUPPORT_OK 时本驱动 FAIL、别家显卡 SKIP 并写
 *      ValidationFlags；查 RESOURCE_REQUIREMENTS 取码流对齐与不透明元数据的大小；
 *   3. 建编码器、编码器堆、输入纹理、重建帧（ENCODER_SUPPORT1 置 RECONSTRUCTED_FRAMES_REQUIRE_TEXTURE_ARRAYS
 *      时用两层的纹理数组，否则每帧一张单独的纹理；不置 READABLE_RECONSTRUCTED_PICTURE_LAYOUT_AVAILABLE 时
 *      加 VIDEO_ENCODE_REFERENCE_ONLY 与 DENY_SHADER_RESOURCE）、码流缓冲、两块元数据缓冲与三条队列；
 *   4. 逐帧：源图样（vencprobe_core.h 的 VpcFillFrame）上传到输入纹理；第 0 帧把宿主写的参数集放在码流
 *      缓冲开头、补零到 CompressedBitstreamBufferAccessAlignment 的倍数，长度作 FrameStartOffset；
 *      队列 A 录 EncodeFrame 后信号栅栏，队列 B 等它、录 ResolveEncoderOutputMetadata，CPU 等队列 B；
 *      读解析后的元数据（错误位 0、字节数大于 0、子区域 1 个、bSize 等于字节数、bStartOffset 0），把这一帧
 *      的码流接到整段码流之后；
 *   5. CBR 两项：60 帧总字节 × 8 ÷ 2 秒与 4 Mbit/s 之差在 ±10% 以内，只在本驱动上判，别家显卡只打印；
 *   6. 解码回读：整段码流按 d3d12probe_vdec.h 的公共解码路径在同一适配器上解码（H.264 用 d12v_h264_walk；
 *      HEVC 用本文件的 d12v_venc_hevc_walk，按 vdecprobe_hevc.h 的纯逻辑解析），每帧读回与 VpcFillFrame
 *      重新生成的同一帧比 Y、U、V 三个平面的 PSNR（VpcPsnr），不低于这一项的源图样与 QP 对应的下限（图样 A
 *      按三档、图样 B 按量化噪声算；CBR 按这一帧元数据的 AverageQP）；H.264 另核每帧解析出的 frame_num 与
 *      POC 与帧计划（d12v_pure_h264_plan）相同。
 *
 * 写法照参考：mesa-26.0.8\src\gallium\drivers\d3d12\ 的 d3d12_video_enc.cpp（两条队列、EncodeFrame 前后的
 * 屏障、ResolveEncoderOutputMetadata、码流缓冲按 GetCustomHeapProperties(READBACK) 的自定义堆、不透明元数据
 * 放 DEFAULT 堆、解析后的元数据放 READBACK 堆）、d3d12_video_enc_h264.cpp 与 _hevc.cpp（图像控制与 GOP）、
 * d3d12_video_buffer.cpp（重建帧的资源标志）。参数集的写法见 d3d12probe_vpure.h。
 *
 * 判定（两层见 d3d12probe_video.h 文件头）：
 *   - 元数据不符、解码回读的帧数不足、frame_num 或 POC 与帧计划不同：通用项，所有适配器上判 FAIL。
 *   - 建对象或某一步被拒（含解码）：d12v_reject（本驱动 FAIL、别家显卡 SKIP，写哪一步与 hr）。
 *   - 队列 A 已执行并信号后队列 B 一侧失败：先在 CPU 上等队列 A 执行完（上限 5 秒，超时两层都判 FAIL 并
 *     重建设备），再释放对象。
 *   - PSNR 下限与 CBR 的码率误差：编码质量与码率控制的期望，D3D12 与 H.264、HEVC 规范都不规定，只在本驱动
 *     上判。别家显卡上 PSNR 低于下限时，INFO 行写首个低于下限的帧号、平面、读数、下限、AverageQP 与低于
 *     下限的帧数，通用项都通过时该项打 SKIP reason=driver_specific_value（d12v_own）；码率误差只打印。
 *   - QP 图各项的平均 QP、第一帧字节数与统计计数：同样是本驱动的取值（硬件按配置块调整或换算），只在本
 *     驱动上判，别家显卡上不符时按 d12v_own 打 INFO 与 SKIP reason=driver_specific_value。
 */
#ifndef D3D12PROBE_VENC_H
#define D3D12PROBE_VENC_H

#define D12V_VENC_MAX_FRAMES 60u
#define D12V_VENC_FPS 30u
#define D12V_VENC_BITRATE 4000000u
#define D12V_VENC_QP 26u
#define D12V_VENC_HDR_CAP 512u     /* 宿主参数集的上限 */
#define D12V_VENC_RESOLVED_BYTES 4096u /* 解析后的元数据缓冲：72 + 24 × 子区域数，FULL_FRAME 时 96 */
#define D12V_VENC_LINES 5u         /* 每项最多打几行不符的帧 */

/* 一项的配置 */
typedef struct D12V_VENC_ITEM {
   const char *name;
   D3D12_VIDEO_ENCODER_CODEC codec;
   unsigned profile;       /* D3D12_VIDEO_ENCODER_PROFILE_H264 或 _HEVC */
   unsigned width, height;
   unsigned frames;
   unsigned pattern;       /* VPC_PATTERN_A 或 VPC_PATTERN_B */
   int cbr;                /* 0 = CQP（I 与 P 的 QP 都是 26），1 = CBR 4 Mbit/s */
   unsigned flags;         /* H.264：编码配置的标志；HEVC：在协商出的一组上另加的标志 */
   unsigned poc_type, log2_fn_m4, log2_poc_m4, pps_id; /* H.264 的 GOP 与 PPS 编号；HEVC 只用 log2_poc_m4 */
   int nonref;             /* 不作参考的帧号，-1 表示没有 */
   int expect;             /* -expect-* 的下标 */
} D12V_VENC_ITEM;

/* 一项的扩展配置（QP 图与统计）。放在单独的表中而不加进 D12V_VENC_ITEM：辅助组的编码工作
 * 按旧字段初始化那一结构，加字段会让它的初始化缺项。下表与 d12v_venc_items 逐项对应。 */
typedef struct D12V_VENC_EXTRA {
   unsigned qp;            /* 固定 QP 的常数 QP（CQP；绝对 QP 图不读它） */
   int qpmap;              /* 0 = 不带图；1 = 相对图；2 = 绝对图 */
   int qpmap_value;        /* 1：图左半的调整量；2：全部块的绝对 QP */
   int stats;              /* 1 = 核对帧内与帧间块数 */
   unsigned expect_avg_qp; /* 非 0：每帧 AverageQP 的期望（本驱动取值） */
   int ltr;                /* 1 = H.264 长期参考与 MMCO（L1T1 序列，跳过无 LTR 的解码回读） */
} D12V_VENC_EXTRA;

/* 一个编码会话 */
typedef struct D12V_ENC {
   D12V_CTX *c;
   const D12V_VENC_ITEM *it;
   D12V_VENC_EXTRA x;
   int hevc;
   ID3D12VideoDevice3 *vdev3;
   /* 各查询与建对象共用的描述（指针指向这里） */
   D3D12_VIDEO_ENCODER_PROFILE_H264 p264;
   D3D12_VIDEO_ENCODER_PROFILE_HEVC p265;
   D3D12_VIDEO_ENCODER_PROFILE_DESC prof;
   D3D12_VIDEO_ENCODER_LEVELS_H264 l264;
   D3D12_VIDEO_ENCODER_LEVEL_TIER_CONSTRAINTS_HEVC l265;
   D3D12_VIDEO_ENCODER_LEVEL_SETTING level;
   unsigned level_enum;
   D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_H264 cfg264;
   D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC cfg265;
   D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION cfg;
   int hevc_set;           /* HEVC 协商出的组号（d12v_hevc_sets 的下标） */
   unsigned hevc_support;  /* 这一组的 SupportFlags */
   D3D12_VIDEO_ENCODER_SEQUENCE_GOP_STRUCTURE_H264 gop264;
   D3D12_VIDEO_ENCODER_SEQUENCE_GOP_STRUCTURE_HEVC gop265;
   D3D12_VIDEO_ENCODER_SEQUENCE_GOP_STRUCTURE gop;
   D3D12_VIDEO_ENCODER_RATE_CONTROL_CQP cqp;
   D3D12_VIDEO_ENCODER_RATE_CONTROL_CBR cbr;
   D3D12_VIDEO_ENCODER_RATE_CONTROL_ABSOLUTE_QP_MAP absmap;
   D3D12_VIDEO_ENCODER_RATE_CONTROL rc;
   D3D12_VIDEO_ENCODER_PICTURE_RESOLUTION_DESC res;
   D3D12_VIDEO_ENCODER_PICTURE_CONTROL_SUBREGIONS_LAYOUT_DATA_SLICES slices;
   D3D12_VIDEO_ENCODER_PICTURE_CONTROL_SUBREGIONS_LAYOUT_DATA layout;
   /* ENCODER_SUPPORT1 与 RESOURCE_REQUIREMENTS 的回答 */
   unsigned support_flags, validation, block;
   unsigned qpmap_block;   /* 能力回答的 QPMapRegionPixelsSize（0 时按 16） */
   unsigned bs_align, md_size;
   /* 对象 */
   ID3D12VideoEncoder *enc;
   ID3D12VideoEncoderHeap *heap;
   D12V_TEX input;
   D12V_TEX recon[2];      /* 不用纹理数组时两张；用时只有 recon[0]（两层） */
   int recon_array;
   ID3D12Resource *bitstream;
   ID3D12Resource *bs_up;  /* 上传暂存：宿主参数集拷进 DEFAULT 堆的码流缓冲用 */
   ID3D12Resource *bs_rb;  /* 回读暂存：码流整段拷出后的常驻映射（bs_map 指着它） */
   uint8_t *bs_map;
   UINT64 bs_cap;
   UINT64 bs_hdr_start;    /* 参数集补零对齐后的 FrameStartOffset（码流缓冲内） */
   ID3D12Resource *md_opaque;
   ID3D12Resource *md_resolved;
   ID3D12Resource *md_up;  /* 上传暂存：解析前的 0xFF 预填拷进 DEFAULT 堆的解析缓冲用 */
   ID3D12Resource *md_rb;  /* 回读暂存：解析后的元数据整段拷出后的常驻映射（md_map 指着它） */
   uint8_t *md_map;
   D12V_QUEUE qa, qb, cq;  /* 编码、解析元数据、上传 */
   uint8_t *src;           /* 一帧源图样（紧凑排列的 NV12） */
   int8_t *qpmap;          /* 本项的 QP 图（每 16×16 一块）；不带图时为 NULL */
   unsigned qpmap_count;
   UINT64 qpmap_plain_bytes; /* 同配置不带图的第一帧字节数（QP 图项用；0 = 没编成） */
   int slot_of[D12V_VENC_MAX_FRAMES]; /* 每帧重建帧所在的槽（-1 = 没有） */
   unsigned fn_of[D12V_VENC_MAX_FRAMES];  /* 每帧的 frame_num（H.264） */
   unsigned poc_of[D12V_VENC_MAX_FRAMES]; /* 每帧的 POC */
   /* 参数集与输出 */
   uint8_t hdr[D12V_VENC_HDR_CAP];
   size_t hdr_bytes;
   uint8_t *stream;        /* 整段码流（参数集 + 各帧的片） */
   size_t stream_bytes, stream_cap;
   UINT64 frame_bytes[D12V_VENC_MAX_FRAMES];
   UINT64 avg_qp[D12V_VENC_MAX_FRAMES];
   UINT64 intra_of[D12V_VENC_MAX_FRAMES]; /* 元数据的帧内块数（解析失败或出错时为 0） */
   UINT64 inter_of[D12V_VENC_MAX_FRAMES];
   UINT64 skip_of[D12V_VENC_MAX_FRAMES];
   UINT64 me_x_of[D12V_VENC_MAX_FRAMES];
   UINT64 me_y_of[D12V_VENC_MAX_FRAMES];
   unsigned md_bad;        /* 元数据不符的帧数 */
   char md_first[200];
   unsigned ltr_bad;       /* LTR 片头核对不符的帧数 */
   char ltr_first[200];
   const char *step;       /* 第一次失败的一步 */
   HRESULT hr;
} D12V_ENC;

static int
d12v_enc_step(D12V_ENC *e, const char *step, HRESULT hr)
{
   if (FAILED(hr) && e->step == NULL) {
      e->step = step;
      e->hr = hr;
   }
   return SUCCEEDED(hr);
}

static int
d12v_enc_take_queue(D12V_ENC *e, const D12V_QUEUE *q, const char *fallback, HRESULT hr)
{
   return d12v_enc_step(e, q->step != NULL ? q->step : fallback, FAILED(q->hr) ? q->hr : hr);
}

/* ---- 1. 报没报 --------------------------------------------------------------------- */

/* 编码区域、codec 与 profile。返回 1 = 照常编码；0 = 已经定论。 */
static int
d12v_venc_start(D12V_CTX *c, const D12V_VENC_ITEM *it)
{
   D3D12_FEATURE_DATA_VIDEO_ENCODER_CODEC cd;
   D3D12_FEATURE_DATA_VIDEO_ENCODER_PROFILE_LEVEL pl;
   D3D12_VIDEO_ENCODER_PROFILE_H264 p264 = (D3D12_VIDEO_ENCODER_PROFILE_H264)it->profile;
   D3D12_VIDEO_ENCODER_PROFILE_HEVC p265 = (D3D12_VIDEO_ENCODER_PROFILE_HEVC)it->profile;
   D3D12_VIDEO_ENCODER_LEVELS_H264 lv264[2];
   D3D12_VIDEO_ENCODER_LEVEL_TIER_CONSTRAINTS_HEVC lv265[2];
   const char *codec = d12v_pure_enc_codec_name((unsigned)it->codec);
   const char *pname = d12v_pure_enc_profile_name((unsigned)it->codec, it->profile);
   HRESULT hr_cd, hr_pl;
   int reported;

   if (!c->area.VideoEncodeSupport) {
      d12v_line(c, "skipped area_encode=0 area_hr=0x%08lx", (unsigned long)c->area_hr);
      d12v_reject(c, "encode_area", c->area_hr);
      return 0;
   }
   memset(&cd, 0, sizeof(cd));
   cd.Codec = it->codec;
   hr_cd = c->vdev->lpVtbl->CheckFeatureSupport(c->vdev, D3D12_FEATURE_VIDEO_ENCODER_CODEC, &cd, (UINT)sizeof(cd));
   memset(&pl, 0, sizeof(pl));
   memset(lv264, 0, sizeof(lv264));
   memset(lv265, 0, sizeof(lv265));
   pl.Codec = it->codec;
   if (it->codec == D3D12_VIDEO_ENCODER_CODEC_H264) {
      pl.Profile.DataSize = (UINT)sizeof(p264);
      pl.Profile.pH264Profile = &p264;
      pl.MinSupportedLevel.DataSize = pl.MaxSupportedLevel.DataSize = (UINT)sizeof(lv264[0]);
      pl.MinSupportedLevel.pH264LevelSetting = &lv264[0];
      pl.MaxSupportedLevel.pH264LevelSetting = &lv264[1];
   } else {
      pl.Profile.DataSize = (UINT)sizeof(p265);
      pl.Profile.pHEVCProfile = &p265;
      pl.MinSupportedLevel.DataSize = pl.MaxSupportedLevel.DataSize = (UINT)sizeof(lv265[0]);
      pl.MinSupportedLevel.pHEVCLevelSetting = &lv265[0];
      pl.MaxSupportedLevel.pHEVCLevelSetting = &lv265[1];
   }
   hr_pl = SUCCEEDED(hr_cd) && cd.IsSupported
              ? c->vdev->lpVtbl->CheckFeatureSupport(c->vdev, D3D12_FEATURE_VIDEO_ENCODER_PROFILE_LEVEL, &pl,
                                                     (UINT)sizeof(pl))
              : S_OK;
   reported = SUCCEEDED(hr_cd) && cd.IsSupported && SUCCEEDED(hr_pl) && pl.IsSupported;
   if (c->own) {
      const int e = g_vexpect[it->expect];
      const D12V_JUDGE j = d12v_pure_expect(reported, e);

      d12v_line(c, "ENCODER_CODEC codec=%s hr=0x%08lx supported=%d PROFILE_LEVEL profile=%s hr=0x%08lx supported=%d "
                   "reported=%d expect=%s judge=%s",
                codec, (unsigned long)hr_cd, cd.IsSupported ? 1 : 0, pname, (unsigned long)hr_pl, pl.IsSupported ? 1 : 0,
                reported, d12v_expect_text(e), d12v_pure_judge_name(j));
      if (j == D12V_JUDGE_FAIL) {
         d12v_fail(c, "codec=%s profile=%s reported=%d expect=%s", codec, pname, reported, d12v_expect_text(e));
         return 0;
      }
      if (j == D12V_JUDGE_SKIP) {
         d12v_skip(c, "reason=codec_not_reported codec=%s profile=%s", codec, pname);
         return 0;
      }
      return reported;
   }
   d12v_line(c, "ENCODER_CODEC codec=%s hr=0x%08lx supported=%d PROFILE_LEVEL profile=%s hr=0x%08lx supported=%d",
             codec, (unsigned long)hr_cd, cd.IsSupported ? 1 : 0, pname, (unsigned long)hr_pl, pl.IsSupported ? 1 : 0);
   if (!reported) {
      d12v_skip(c, "reason=codec_not_reported codec=%s profile=%s hr_codec=0x%08lx hr_profile_level=0x%08lx", codec, pname,
                (unsigned long)hr_cd, (unsigned long)hr_pl);
      return 0;
   }
   return 1;
}

/* ---- 2. 协商 ----------------------------------------------------------------------- */

/* 本驱动的适配器上协商不过判 FAIL，别家显卡上打 SKIP（都写原因） */
#if defined(__clang__) || defined(__GNUC__)
__attribute__((format(__printf__, 2, 3)))
#endif
static void
d12v_venc_unsupported(D12V_CTX *c, const char *fmt, ...)
{
   char buf[400];
   va_list ap;

   va_start(ap, fmt);
   vsnprintf(buf, sizeof(buf), fmt, ap);
   va_end(ap);
   if (c->own)
      d12v_fail(c, "%s", buf);
   else
      d12v_skip(c, "%s", buf);
}

/* 描述：profile、level（这一尺寸 30/1 所需的最小 level，不低于 PROFILE_LEVEL 回答的最小值）、GOP、
 * 码率控制与 FULL_FRAME 的切片方式 */
static void
d12v_venc_describe(D12V_ENC *e)
{
   const D12V_VENC_ITEM *it = e->it;
   const int need = e->hevc ? d12v_pure_hevc_min_level(it->width, it->height, D12V_VENC_FPS, 1u)
                            : d12v_pure_h264_min_level(it->width, it->height, D12V_VENC_FPS, 1u);

   e->level_enum = need < 0 ? 0u : (unsigned)need;
   if (e->hevc) {
      e->p265 = (D3D12_VIDEO_ENCODER_PROFILE_HEVC)it->profile;
      e->prof.DataSize = (UINT)sizeof(e->p265);
      e->prof.pHEVCProfile = &e->p265;
      e->l265.Level = (D3D12_VIDEO_ENCODER_LEVELS_HEVC)e->level_enum;
      e->l265.Tier = D3D12_VIDEO_ENCODER_TIER_HEVC_MAIN;
      e->level.DataSize = (UINT)sizeof(e->l265);
      e->level.pHEVCLevelSetting = &e->l265;
      e->gop265.GOPLength = it->frames;
      e->gop265.PPicturePeriod = 1;
      e->gop265.log2_max_pic_order_cnt_lsb_minus4 = (UCHAR)it->log2_poc_m4;
      e->gop.DataSize = (UINT)sizeof(e->gop265);
      e->gop.pHEVCGroupOfPictures = &e->gop265;
   } else {
      e->p264 = (D3D12_VIDEO_ENCODER_PROFILE_H264)it->profile;
      e->prof.DataSize = (UINT)sizeof(e->p264);
      e->prof.pH264Profile = &e->p264;
      e->l264 = (D3D12_VIDEO_ENCODER_LEVELS_H264)e->level_enum;
      e->level.DataSize = (UINT)sizeof(e->l264);
      e->level.pH264LevelSetting = &e->l264;
      e->gop264.GOPLength = it->frames;
      e->gop264.PPicturePeriod = 1;
      e->gop264.pic_order_cnt_type = (UCHAR)it->poc_type;
      e->gop264.log2_max_frame_num_minus4 = (UCHAR)it->log2_fn_m4;
      e->gop264.log2_max_pic_order_cnt_lsb_minus4 = (UCHAR)it->log2_poc_m4;
      e->gop.DataSize = (UINT)sizeof(e->gop264);
      e->gop.pH264GroupOfPictures = &e->gop264;
   }
   e->cqp.ConstantQP_FullIntracodedFrame = e->x.qp;
   e->cqp.ConstantQP_InterPredictedFrame_PrevRefOnly = e->x.qp;
   e->cqp.ConstantQP_InterPredictedFrame_BiDirectionalRef = e->x.qp;
   e->cbr.TargetBitRate = D12V_VENC_BITRATE;
   e->rc.Flags = D3D12_VIDEO_ENCODER_RATE_CONTROL_FLAG_NONE;
   e->rc.TargetFrameRate.Numerator = D12V_VENC_FPS;
   e->rc.TargetFrameRate.Denominator = 1;
   if (it->cbr) {
      e->rc.Mode = D3D12_VIDEO_ENCODER_RATE_CONTROL_MODE_CBR;
      e->rc.ConfigParams.DataSize = (UINT)sizeof(e->cbr);
      e->rc.ConfigParams.pConfiguration_CBR = &e->cbr;
   } else if (e->x.qpmap == 2) {
      /* 绝对 QP 图：块 QP 全由图给，码率控制不收常数 QP 参数 */
      e->rc.Mode = D3D12_VIDEO_ENCODER_RATE_CONTROL_MODE_ABSOLUTE_QP_MAP;
      e->rc.ConfigParams.DataSize = (UINT)sizeof(e->absmap);
      e->rc.ConfigParams.pConfiguration_AbsoluteQPMap = &e->absmap;
   } else {
      e->rc.Mode = D3D12_VIDEO_ENCODER_RATE_CONTROL_MODE_CQP;
      e->rc.ConfigParams.DataSize = (UINT)sizeof(e->cqp);
      e->rc.ConfigParams.pConfiguration_CQP = &e->cqp;
      if (e->x.qpmap == 1)
         e->rc.Flags = D3D12_VIDEO_ENCODER_RATE_CONTROL_FLAG_ENABLE_DELTA_QP;
   }
   e->res.Width = it->width;
   e->res.Height = it->height;
   e->layout.DataSize = (UINT)sizeof(e->slices);
   e->layout.pSlicesPartition_H264 = &e->slices;
}

/* 编码配置：H.264 取这一项的标志；HEVC 依次试 d12v_hevc_sets，取第一组 IsSupported 的，另加这一项的
 * 标志，要求 AMP 时加 USE_ASYMETRIC_MOTION_PARTITION（照 mesa）。返回 1 = 有配置。 */
static int
d12v_venc_config(D12V_ENC *e)
{
   D12V_CTX *c = e->c;

   if (!e->hevc) {
      e->cfg264.ConfigurationFlags = (D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_H264_FLAGS)e->it->flags;
      e->cfg264.DirectModeConfig = D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_H264_DIRECT_MODES_DISABLED;
      e->cfg264.DisableDeblockingFilterConfig =
          D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_H264_SLICES_DEBLOCKING_MODE_0_ALL_LUMA_CHROMA_SLICE_BLOCK_EDGES_ALWAYS_FILTERED;
      e->cfg.DataSize = (UINT)sizeof(e->cfg264);
      e->cfg.pH264Config = &e->cfg264;
      d12v_line(c, "config codec=H264 flags=0x%x direct=0 deblocking_mode=0", (unsigned)e->cfg264.ConfigurationFlags);
      return 1;
   }
   e->hevc_set = -1;
   for (unsigned k = 0; k < D12V_HEVC_SETS && e->hevc_set < 0; k++) {
      D3D12_FEATURE_DATA_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT cs;
      D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT_HEVC h = d12v_hevc_sets[k];
      HRESULT hr;

      memset(&cs, 0, sizeof(cs));
      cs.Codec = D3D12_VIDEO_ENCODER_CODEC_HEVC;
      cs.Profile = e->prof;
      cs.CodecSupportLimits.DataSize = (UINT)sizeof(h);
      cs.CodecSupportLimits.pHEVCSupport = &h;
      hr = c->vdev->lpVtbl->CheckFeatureSupport(c->vdev, D3D12_FEATURE_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT, &cs,
                                                (UINT)sizeof(cs));
      d12v_line(c, "CODEC_CONFIGURATION_SUPPORT codec=HEVC set=%u%s cu=%u..%u tu=%u..%u depth=%u/%u hr=0x%08lx supported=%d "
                   "flags=0x%x",
                k, k == 0 ? "(driver)" : "(mesa)", 8u << (unsigned)d12v_hevc_sets[k].MinLumaCodingUnitSize,
                8u << (unsigned)d12v_hevc_sets[k].MaxLumaCodingUnitSize,
                4u << (unsigned)d12v_hevc_sets[k].MinLumaTransformUnitSize,
                4u << (unsigned)d12v_hevc_sets[k].MaxLumaTransformUnitSize,
                (unsigned)d12v_hevc_sets[k].max_transform_hierarchy_depth_inter,
                (unsigned)d12v_hevc_sets[k].max_transform_hierarchy_depth_intra, (unsigned long)hr, cs.IsSupported ? 1 : 0,
                (unsigned)h.SupportFlags);
      if (SUCCEEDED(hr) && cs.IsSupported) {
         e->hevc_set = (int)k;
         e->hevc_support = (unsigned)h.SupportFlags;
      }
   }
   if (e->hevc_set < 0) {
      d12v_venc_unsupported(c, "reason=no_hevc_configuration sets_tried=%u", D12V_HEVC_SETS);
      return 0;
   }
   {
      const D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT_HEVC *h = &d12v_hevc_sets[e->hevc_set];

      e->cfg265.ConfigurationFlags = (D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_FLAGS)e->it->flags;
      if (e->hevc_support & D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT_HEVC_FLAG_ASYMETRIC_MOTION_PARTITION_REQUIRED)
         e->cfg265.ConfigurationFlags |= D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_FLAG_USE_ASYMETRIC_MOTION_PARTITION;
      e->cfg265.MinLumaCodingUnitSize = h->MinLumaCodingUnitSize;
      e->cfg265.MaxLumaCodingUnitSize = h->MaxLumaCodingUnitSize;
      e->cfg265.MinLumaTransformUnitSize = h->MinLumaTransformUnitSize;
      e->cfg265.MaxLumaTransformUnitSize = h->MaxLumaTransformUnitSize;
      e->cfg265.max_transform_hierarchy_depth_inter = h->max_transform_hierarchy_depth_inter;
      e->cfg265.max_transform_hierarchy_depth_intra = h->max_transform_hierarchy_depth_intra;
   }
   e->cfg.DataSize = (UINT)sizeof(e->cfg265);
   e->cfg.pHEVCConfig = &e->cfg265;
   d12v_line(c, "config codec=HEVC set=%d flags=0x%x", e->hevc_set, (unsigned)e->cfg265.ConfigurationFlags);
   return 1;
}

/* ENCODER_SUPPORT1 与 RESOURCE_REQUIREMENTS。返回 1 = 可以编码。 */
static int
d12v_venc_support(D12V_ENC *e)
{
   D12V_CTX *c = e->c;
   D3D12_FEATURE_DATA_VIDEO_ENCODER_SUPPORT1 sp;
   D3D12_FEATURE_DATA_VIDEO_ENCODER_RESOLUTION_SUPPORT_LIMITS lim;
   D3D12_FEATURE_DATA_VIDEO_ENCODER_RESOURCE_REQUIREMENTS rr;
   D3D12_VIDEO_ENCODER_PROFILE_H264 sp264 = D3D12_VIDEO_ENCODER_PROFILE_H264_MAIN;
   D3D12_VIDEO_ENCODER_PROFILE_HEVC sp265 = D3D12_VIDEO_ENCODER_PROFILE_HEVC_MAIN;
   D3D12_VIDEO_ENCODER_LEVELS_H264 sl264 = D3D12_VIDEO_ENCODER_LEVELS_H264_1;
   D3D12_VIDEO_ENCODER_LEVEL_TIER_CONSTRAINTS_HEVC sl265;
   HRESULT hr;

   /* ABSOLUTE_QP_MAP 一项先查第 36 类（ENCODER_RATE_CONTROL_MODE）：本驱动只在设备启用的视频特性
    * 版本不低于 41 时报这一模式（低于 41 时运行时在驱动之前拒绝带 QP 图的帧）。不报时打 SKIP；
    * 报了而 ENCODER_SUPPORT1 不给 GENERAL_SUPPORT_OK 时，由下面的判定按能力与查询不一致判。 */
   if (e->x.qpmap == 2) {
      D3D12_FEATURE_DATA_VIDEO_ENCODER_RATE_CONTROL_MODE rcm;

      memset(&rcm, 0, sizeof(rcm));
      rcm.Codec = e->it->codec;
      rcm.RateControlMode = D3D12_VIDEO_ENCODER_RATE_CONTROL_MODE_ABSOLUTE_QP_MAP;
      hr = c->vdev->lpVtbl->CheckFeatureSupport(c->vdev, D3D12_FEATURE_VIDEO_ENCODER_RATE_CONTROL_MODE, &rcm,
                                                (UINT)sizeof(rcm));
      d12v_line(c, "ENCODER_RATE_CONTROL_MODE mode=ABSOLUTE_QP_MAP hr=0x%08lx supported=%d", (unsigned long)hr,
                rcm.IsSupported ? 1 : 0);
      if (FAILED(hr) && !d12v_pure_hr_unsupported(hr)) {
         d12v_reject(c, "rate_control_mode", hr);
         return 0;
      }
      if (FAILED(hr) || !rcm.IsSupported) {
         d12v_skip(c, "reason=absolute_qp_map_not_reported hr=0x%08lx codec=%s", (unsigned long)hr,
                   e->hevc ? "HEVC" : "H264");
         return 0;
      }
   }

   memset(&sp, 0, sizeof(sp));
   memset(&lim, 0, sizeof(lim));
   memset(&sl265, 0, sizeof(sl265));
   sp.Codec = e->it->codec;
   sp.InputFormat = DXGI_FORMAT_NV12;
   sp.CodecConfiguration = e->cfg;
   sp.CodecGopSequence = e->gop;
   sp.RateControl = e->rc;
   sp.IntraRefresh = D3D12_VIDEO_ENCODER_INTRA_REFRESH_MODE_NONE;
   sp.SubregionFrameEncoding = D3D12_VIDEO_ENCODER_FRAME_SUBREGION_LAYOUT_MODE_FULL_FRAME;
   sp.ResolutionsListCount = 1;
   sp.pResolutionList = &e->res;
   /* LTR 项先查 CODEC_PICTURE_CONTROL_SUPPORT：未报 ltr>=1 且 dpb>=2 时，若给了
    * -expect-h264ltr on 且为本驱动则判 FAIL，否则判 SKIP（缺省开关下不报错）。 */
   if (e->x.ltr != 0) {
      D3D12_FEATURE_DATA_VIDEO_ENCODER_CODEC_PICTURE_CONTROL_SUPPORT pc;
      D3D12_VIDEO_ENCODER_CODEC_PICTURE_CONTROL_SUPPORT_H264 h264pc;

      memset(&pc, 0, sizeof(pc));
      memset(&h264pc, 0, sizeof(h264pc));
      pc.Codec = e->it->codec;
      pc.Profile = e->prof;
      pc.PictureSupport.DataSize = (UINT)sizeof(h264pc);
      pc.PictureSupport.pH264Support = &h264pc;
      hr = c->vdev->lpVtbl->CheckFeatureSupport(c->vdev, D3D12_FEATURE_VIDEO_ENCODER_CODEC_PICTURE_CONTROL_SUPPORT, &pc,
                                                (UINT)sizeof(pc));
      d12v_line(c, "LTR_SUPPORT hr=0x%08lx supported=%d dpb=%u ltr=%u", (unsigned long)hr, pc.IsSupported ? 1 : 0,
                h264pc.MaxDPBCapacity, h264pc.MaxLongTermReferences);
      if (FAILED(hr) || !pc.IsSupported || h264pc.MaxLongTermReferences < 1u || h264pc.MaxDPBCapacity < 2u) {
         if (c->own && g_vexpect[D12V_EXP_H264LTR] == 1)
            d12v_fail(c, "ltr_not_reported dpb=%u ltr=%u (-expect-h264ltr on)", h264pc.MaxDPBCapacity,
                      h264pc.MaxLongTermReferences);
         else
            d12v_skip(c, "reason=ltr_not_reported dpb=%u ltr=%u", h264pc.MaxDPBCapacity, h264pc.MaxLongTermReferences);
         return 0;
      }
   }
   sp.MaxReferenceFramesInDPB = e->x.ltr != 0 ? 2u : 1u;
   sp.pResolutionDependentSupport = &lim;
   sp.SubregionFrameEncodingData = e->layout;
   if (e->hevc) {
      sp.SuggestedProfile.DataSize = (UINT)sizeof(sp265);
      sp.SuggestedProfile.pHEVCProfile = &sp265;
      sp.SuggestedLevel.DataSize = (UINT)sizeof(sl265);
      sp.SuggestedLevel.pHEVCLevelSetting = &sl265;
   } else {
      sp.SuggestedProfile.DataSize = (UINT)sizeof(sp264);
      sp.SuggestedProfile.pH264Profile = &sp264;
      sp.SuggestedLevel.DataSize = (UINT)sizeof(sl264);
      sp.SuggestedLevel.pH264LevelSetting = &sl264;
   }
   hr = c->vdev->lpVtbl->CheckFeatureSupport(c->vdev, D3D12_FEATURE_VIDEO_ENCODER_SUPPORT1, &sp, (UINT)sizeof(sp));
   e->support_flags = (unsigned)sp.SupportFlags;
   e->validation = (unsigned)sp.ValidationFlags;
   e->block = lim.SubregionBlockPixelsSize;
   e->qpmap_block = lim.QPMapRegionPixelsSize != 0u ? lim.QPMapRegionPixelsSize : 16u;
   d12v_line(c, "ENCODER_SUPPORT1 size=%ux%u rc=%s level=%u hr=0x%08lx support=0x%x validation=0x%x subregion_block=%u "
                "suggested_level=%u texture_arrays=%d readable_recon=%d",
             e->it->width, e->it->height, e->it->cbr ? "CBR" : e->x.qpmap == 2 ? "ABS" : "CQP", e->level_enum,
             (unsigned long)hr, e->support_flags, e->validation, e->block,
             e->hevc ? (unsigned)sl265.Level : (unsigned)sl264,
             (e->support_flags & D3D12_VIDEO_ENCODER_SUPPORT_FLAG_RECONSTRUCTED_FRAMES_REQUIRE_TEXTURE_ARRAYS) ? 1 : 0,
             (e->support_flags & D3D12_VIDEO_ENCODER_SUPPORT_FLAG_READABLE_RECONSTRUCTED_PICTURE_LAYOUT_AVAILABLE) ? 1 : 0);
   if (FAILED(hr) || !(e->support_flags & D3D12_VIDEO_ENCODER_SUPPORT_FLAG_GENERAL_SUPPORT_OK)) {
      /* 相对 QP 图一项带 ENABLE_DELTA_QP 查询；驱动不报 QP 图时判码率配置不支持。去掉这一标志再查
       * 一次：同一配置支持且不置 RATE_CONTROL_DELTA_QP_AVAILABLE 时是"没有报告 QP 图"，打 SKIP；
       * 置了该位而带标志的查询不支持时是能力与查询不一致，照常判。 */
      if (SUCCEEDED(hr) && e->x.qpmap == 1 &&
          (sp.RateControl.Flags & D3D12_VIDEO_ENCODER_RATE_CONTROL_FLAG_ENABLE_DELTA_QP) != 0) {
         HRESULT hr_plain;

         sp.RateControl.Flags = (D3D12_VIDEO_ENCODER_RATE_CONTROL_FLAGS)(
            (unsigned)sp.RateControl.Flags & ~(unsigned)D3D12_VIDEO_ENCODER_RATE_CONTROL_FLAG_ENABLE_DELTA_QP);
         sp.ValidationFlags = D3D12_VIDEO_ENCODER_VALIDATION_FLAG_NONE;
         sp.SupportFlags = D3D12_VIDEO_ENCODER_SUPPORT_FLAG_NONE;
         hr_plain = c->vdev->lpVtbl->CheckFeatureSupport(c->vdev, D3D12_FEATURE_VIDEO_ENCODER_SUPPORT1, &sp,
                                                         (UINT)sizeof(sp));
         d12v_line(c, "ENCODER_SUPPORT1 without ENABLE_DELTA_QP hr=0x%08lx support=0x%x validation=0x%x",
                   (unsigned long)hr_plain, (unsigned)sp.SupportFlags, (unsigned)sp.ValidationFlags);
         if (SUCCEEDED(hr_plain) && (sp.SupportFlags & D3D12_VIDEO_ENCODER_SUPPORT_FLAG_GENERAL_SUPPORT_OK) &&
             !(sp.SupportFlags & D3D12_VIDEO_ENCODER_SUPPORT_FLAG_RATE_CONTROL_DELTA_QP_AVAILABLE)) {
            d12v_skip(c, "reason=qpmap_not_reported support=0x%x validation=0x%x with ENABLE_DELTA_QP, support=0x%x "
                         "without it, codec=%s",
                      e->support_flags, e->validation, (unsigned)sp.SupportFlags, e->hevc ? "HEVC" : "H264");
            return 0;
         }
      }
      d12v_venc_unsupported(c, "reason=encoder_support hr=0x%08lx support=0x%x validation=0x%x", (unsigned long)hr,
                            e->support_flags, e->validation);
      return 0;
   }
   /* QP 图与统计五项要 RATE_CONTROL_DELTA_QP_AVAILABLE：不报时通用前提不成立，打 SKIP 不判失败 */
   if ((e->x.qpmap != 0 || e->x.stats != 0) &&
       !(e->support_flags & D3D12_VIDEO_ENCODER_SUPPORT_FLAG_RATE_CONTROL_DELTA_QP_AVAILABLE)) {
      d12v_skip(c, "reason=qpmap_not_reported support=0x%x validation=0x%x codec=%s", e->support_flags, e->validation,
                e->hevc ? "HEVC" : "H264");
      return 0;
   }
   if (e->hevc && e->block == 0u) {
      d12v_venc_unsupported(c, "reason=encoder_support subregion_block=0");
      return 0;
   }
   memset(&rr, 0, sizeof(rr));
   rr.Codec = e->it->codec;
   rr.Profile = e->prof;
   rr.InputFormat = DXGI_FORMAT_NV12;
   rr.PictureTargetResolution = e->res;
   hr = c->vdev->lpVtbl->CheckFeatureSupport(c->vdev, D3D12_FEATURE_VIDEO_ENCODER_RESOURCE_REQUIREMENTS, &rr,
                                             (UINT)sizeof(rr));
   e->bs_align = rr.CompressedBitstreamBufferAccessAlignment != 0u ? rr.CompressedBitstreamBufferAccessAlignment : 1u;
   e->md_size = rr.MaxEncoderOutputMetadataBufferSize;
   d12v_line(c, "ENCODER_RESOURCE_REQUIREMENTS hr=0x%08lx supported=%d bitstream_align=%u metadata_align=%u max_metadata=%u",
             (unsigned long)hr, rr.IsSupported ? 1 : 0, rr.CompressedBitstreamBufferAccessAlignment,
             rr.EncoderMetadataBufferAccessAlignment, rr.MaxEncoderOutputMetadataBufferSize);
   if (FAILED(hr) || !rr.IsSupported) {
      d12v_reject(c, "resource_requirements", FAILED(hr) ? hr : E_FAIL);
      return 0;
   }
   return 1;
}

/* 宿主写的参数集（d3d12probe_vpure.h） */
static int
d12v_venc_headers(D12V_ENC *e)
{
   const D12V_VENC_ITEM *it = e->it;

   if (e->hevc) {
      D12V_HEVC_HDR h;
      const unsigned f = (unsigned)e->cfg265.ConfigurationFlags;

      memset(&h, 0, sizeof(h));
      h.profile_idc = it->profile + 1u;
      h.tier = 0;
      h.level_idc = d12v_pure_hevc_level_idc(e->level_enum);
      h.width = it->width;
      h.height = it->height;
      h.block = e->block;
      h.log2_min_cu = 3u + (unsigned)e->cfg265.MinLumaCodingUnitSize;
      h.log2_max_cu = 3u + (unsigned)e->cfg265.MaxLumaCodingUnitSize;
      h.log2_min_tu = 2u + (unsigned)e->cfg265.MinLumaTransformUnitSize;
      h.log2_max_tu = 2u + (unsigned)e->cfg265.MaxLumaTransformUnitSize;
      h.depth_inter = e->cfg265.max_transform_hierarchy_depth_inter;
      h.depth_intra = e->cfg265.max_transform_hierarchy_depth_intra;
      h.amp = (f & D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_FLAG_USE_ASYMETRIC_MOTION_PARTITION) != 0u;
      h.sao = (f & D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_FLAG_ENABLE_SAO_FILTER) != 0u;
      h.constrained_intra = (f & D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_FLAG_USE_CONSTRAINED_INTRAPREDICTION) != 0u;
      h.transform_skip = (f & D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_FLAG_ENABLE_TRANSFORM_SKIPPING) != 0u;
      h.long_term = (f & D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_FLAG_ENABLE_LONG_TERM_REFERENCES) != 0u;
      h.loop_filter_across_slices = (f & D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_FLAG_DISABLE_LOOP_FILTER_ACROSS_SLICES) == 0u;
      h.log2_max_poc_lsb_minus4 = it->log2_poc_m4;
      h.max_refs = 1;
      h.l0_refs = 1;
      h.l1_refs = 0;
      e->hdr_bytes = d12v_pure_hevc_headers(&h, e->hdr, sizeof(e->hdr));
      d12v_line(e->c, "headers VPS+SPS+PPS bytes=%zu coded=%ux%u conformance_window=%u/%u level_idc=%u cu=%u..%u tu=%u..%u "
                      "depth=%u/%u amp=%u sao=%u loop_filter_across_slices=%u",
                e->hdr_bytes, d12v_pure_hevc_coded(it->width, e->block), d12v_pure_hevc_coded(it->height, e->block),
                (d12v_pure_hevc_coded(it->width, e->block) - it->width) >> 1,
                (d12v_pure_hevc_coded(it->height, e->block) - it->height) >> 1, h.level_idc, 1u << h.log2_min_cu,
                1u << h.log2_max_cu, 1u << h.log2_min_tu, 1u << h.log2_max_tu, h.depth_inter, h.depth_intra, h.amp, h.sao,
                h.loop_filter_across_slices);
   } else {
      D12V_H264_HDR h;
      const unsigned f = (unsigned)e->cfg264.ConfigurationFlags;

      memset(&h, 0, sizeof(h));
      h.profile_idc = it->profile == D3D12_VIDEO_ENCODER_PROFILE_H264_HIGH ? 100u : 77u;
      h.level_idc = d12v_pure_h264_level_idc(e->level_enum);
      h.sps_id = 0;
      h.pps_id = it->pps_id;
      h.width = it->width;
      h.height = it->height;
      h.log2_max_frame_num_minus4 = it->log2_fn_m4;
      h.poc_type = it->poc_type;
      h.log2_max_poc_lsb_minus4 = it->log2_poc_m4;
      h.max_num_ref_frames = 1;
      h.cabac = (f & D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_H264_FLAG_ENABLE_CABAC_ENCODING) != 0u;
      h.constrained_intra = (f & D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_H264_FLAG_USE_CONSTRAINED_INTRAPREDICTION) != 0u;
      h.transform_8x8 = (f & D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_H264_FLAG_USE_ADAPTIVE_8x8_TRANSFORM) != 0u;
      h.l0_refs = 1;
      e->hdr_bytes = d12v_pure_h264_headers(&h, e->hdr, sizeof(e->hdr));
      d12v_line(e->c, "headers SPS+PPS bytes=%zu profile_idc=%u level_idc=%u pps_id=%u poc_type=%u log2_max_frame_num_minus4=%u "
                      "log2_max_poc_lsb_minus4=%u cabac=%u constrained_intra=%u transform_8x8=%u",
                e->hdr_bytes, h.profile_idc, h.level_idc, h.pps_id, h.poc_type, h.log2_max_frame_num_minus4,
                h.log2_max_poc_lsb_minus4, h.cabac, h.constrained_intra, h.transform_8x8);
   }
   if (e->hdr_bytes == 0u) {
      d12v_fail(e->c, "step=write_headers (the parameter sets do not fit in %u bytes)", D12V_VENC_HDR_CAP);
      return 0;
   }
   return 1;
}

/* ---- 3. 建对象 --------------------------------------------------------------------- */

static void
d12v_venc_close(D12V_ENC *e)
{
   d12v_queue_close(&e->qa);
   d12v_queue_close(&e->qb);
   d12v_queue_close(&e->cq);
   if (e->bitstream != NULL)
      e->bitstream->lpVtbl->Release(e->bitstream);
   if (e->bs_up != NULL)
      e->bs_up->lpVtbl->Release(e->bs_up);
   if (e->bs_rb != NULL) {
      if (e->bs_map != NULL)
         e->bs_rb->lpVtbl->Unmap(e->bs_rb, 0, NULL);
      e->bs_rb->lpVtbl->Release(e->bs_rb);
   }
   if (e->md_opaque != NULL)
      e->md_opaque->lpVtbl->Release(e->md_opaque);
   if (e->md_resolved != NULL)
      e->md_resolved->lpVtbl->Release(e->md_resolved);
   if (e->md_up != NULL)
      e->md_up->lpVtbl->Release(e->md_up);
   if (e->md_rb != NULL) {
      if (e->md_map != NULL)
         e->md_rb->lpVtbl->Unmap(e->md_rb, 0, NULL);
      e->md_rb->lpVtbl->Release(e->md_rb);
   }
   d12v_tex_release(&e->input);
   d12v_tex_release(&e->recon[0]);
   d12v_tex_release(&e->recon[1]);
   if (e->heap != NULL)
      e->heap->lpVtbl->Release(e->heap);
   if (e->enc != NULL)
      e->enc->lpVtbl->Release(e->enc);
   if (e->vdev3 != NULL)
      e->vdev3->lpVtbl->Release(e->vdev3);
   free(e->qpmap);
   free(e->src);
   free(e->stream);
}

/* 码流缓冲三件：编码器写片的缓冲建在 DEFAULT 堆（EncodeFrame 的
 * D3D12_VIDEO_ENCODER_COMPRESSED_BITSTREAM 在自定义堆上只收 CPUPageProperty 不
 * 为 WRITE_BACK 的建法，而 GetCustomHeapProperties(READBACK) 映成 CUSTOM +
 * WRITE_BACK，视频架构答 IOCoherent=FALSE 时 EncodeFrame 拒收，见 docs 的编码
 * 运行时规则一节）。宿主的写入（参数集、预填）与读取都经同大的 UPLOAD、
 * READBACK 暂存拷入拷出；READBACK 暂存常驻映射成 bs_map。三个缓冲都停在
 * COMMON，供后续列表隐式提升。 */
static HRESULT
d12v_venc_bitstream(D12V_ENC *e)
{
   HRESULT hr;

   hr = d12p_buffer_create(e->c->dev, D3D12_HEAP_TYPE_DEFAULT, e->bs_cap, D3D12_RESOURCE_FLAG_NONE, &e->bitstream);
   if (!d12v_enc_step(e, "bitstream_buffer", hr))
      return hr;
   hr = d12p_buffer_create(e->c->dev, D3D12_HEAP_TYPE_UPLOAD, e->bs_cap, D3D12_RESOURCE_FLAG_NONE, &e->bs_up);
   if (!d12v_enc_step(e, "bitstream_upload_buffer", hr))
      return hr;
   hr = d12p_buffer_create(e->c->dev, D3D12_HEAP_TYPE_READBACK, e->bs_cap, D3D12_RESOURCE_FLAG_NONE, &e->bs_rb);
   if (!d12v_enc_step(e, "bitstream_readback_buffer", hr))
      return hr;
   hr = e->bs_rb->lpVtbl->Map(e->bs_rb, 0, NULL, (void **)&e->bs_map);
   d12v_enc_step(e, "bitstream_readback_map", hr);
   return hr;
}

/* 把 UPLOAD 暂存的 [0, bytes) 拷进码流缓冲（调用前先把内容写进暂存）。走复制
 * 队列并在 CPU 上等完，之后的编码列表按 COMMON 状态隐式提升使用码流缓冲。
 * bytes 为 0 时什么都不做。失败的一步写进 cq->step/cq->hr。 */
static HRESULT
d12v_venc_bitstream_write(D12V_ENC *e, UINT64 bytes)
{
   HRESULT hr;

   if (bytes == 0u)
      return S_OK;
   hr = d12v_queue_begin(&e->cq);
   if (SUCCEEDED(hr)) {
      e->cq.gfx->lpVtbl->CopyBufferRegion(e->cq.gfx, e->bitstream, 0, e->bs_up, 0, (UINT)bytes);
      hr = d12v_queue_finish(&e->cq);
   }
   if (FAILED(hr) && e->cq.step == NULL)
      d12v_queue_step(&e->cq, "bitstream_copy_in", hr);
   return hr;
}

/* 把码流缓冲整段拷进常驻映射的回读暂存，供 bs_map 读取。调用时编码列表已在
 * CPU 上等完（d12v_queue_finish），码流内容不再变化；复制队列上缓冲已从写状
 * 态衰减回 COMMON，隐式提升作 COPY_SOURCE。失败的一步写进 cq->step/cq->hr。 */
static HRESULT
d12v_venc_bitstream_read(D12V_ENC *e)
{
   HRESULT hr;

   hr = d12v_queue_begin(&e->cq);
   if (SUCCEEDED(hr)) {
      e->cq.gfx->lpVtbl->CopyBufferRegion(e->cq.gfx, e->bs_rb, 0, e->bitstream, 0, (UINT)e->bs_cap);
      hr = d12v_queue_finish(&e->cq);
   }
   if (FAILED(hr) && e->cq.step == NULL)
      d12v_queue_step(&e->cq, "bitstream_copy_out", hr);
   return hr;
}

/* 解析后的元数据缓冲（DEFAULT 堆，CPU 不能直写）整段填 0xFF：解析之后仍是
 * 0xFF 说明 ResolveEncoderOutputMetadata 没有写这块缓冲，与"写了全 0"（字节数
 * 0、子区域 0）区分开。走复制队列并在 CPU 上等完；复制后缓冲衰减回 COMMON，
 * 解析列表再把它隐式提升到 VIDEO_ENCODE_WRITE（回读堆上不允许这个状态，显式
 * 屏障被调试层按 ERROR 741 拒绝）。失败的一步写进 cq->step/cq->hr。 */
static HRESULT
d12v_venc_md_prefill(D12V_ENC *e)
{
   uint8_t *up = NULL;
   HRESULT hr;

   hr = e->md_up->lpVtbl->Map(e->md_up, 0, NULL, (void **)&up);
   if (!d12v_enc_step(e, "resolved_metadata_prefill_map", hr))
      return hr;
   memset(up, 0xFF, D12V_VENC_RESOLVED_BYTES);
   e->md_up->lpVtbl->Unmap(e->md_up, 0, NULL);
   hr = d12v_queue_begin(&e->cq);
   if (SUCCEEDED(hr)) {
      e->cq.gfx->lpVtbl->CopyBufferRegion(e->cq.gfx, e->md_resolved, 0, e->md_up, 0, D12V_VENC_RESOLVED_BYTES);
      hr = d12v_queue_finish(&e->cq);
   }
   if (FAILED(hr) && e->cq.step == NULL)
      d12v_queue_step(&e->cq, "resolved_metadata_prefill", hr);
   return hr;
}

/* 编码一帧之后的读出：码流整段与解析后的元数据整段各拷进常驻映射的回读暂存
 * （bs_map、md_map），一次提交。失败的一步写进 cq->step/cq->hr。 */
static HRESULT
d12v_venc_frame_readout(D12V_ENC *e)
{
   HRESULT hr;

   hr = d12v_queue_begin(&e->cq);
   if (SUCCEEDED(hr)) {
      e->cq.gfx->lpVtbl->CopyBufferRegion(e->cq.gfx, e->bs_rb, 0, e->bitstream, 0, (UINT)e->bs_cap);
      e->cq.gfx->lpVtbl->CopyBufferRegion(e->cq.gfx, e->md_rb, 0, e->md_resolved, 0, D12V_VENC_RESOLVED_BYTES);
      hr = d12v_queue_finish(&e->cq);
   }
   if (FAILED(hr) && e->cq.step == NULL)
      d12v_queue_step(&e->cq, "frame_readout", hr);
   return hr;
}

/* 建编码器、堆、纹理、缓冲与队列。失败的一步写进 e->step/e->hr。 */
static int
d12v_venc_open(D12V_ENC *e)
{
   D12V_CTX *c = e->c;
   const D12V_VENC_ITEM *it = e->it;
   D3D12_VIDEO_ENCODER_DESC ed;
   D3D12_VIDEO_ENCODER_HEAP_DESC hd;
   D3D12_RESOURCE_FLAGS rflags = D3D12_RESOURCE_FLAG_NONE;
   HRESULT hr;

   e->src = (uint8_t *)malloc((size_t)it->width * it->height * 3u / 2u);
   e->stream_cap = (size_t)it->frames * ((size_t)it->width * it->height * 3u / 2u + 4096u) + D12V_VENC_HDR_CAP;
   e->stream = (uint8_t *)malloc(e->stream_cap);
   if (e->src == NULL || e->stream == NULL) {
      d12v_enc_step(e, "host_memory", E_OUTOFMEMORY);
      return 0;
   }
   /* QP 图：每 16×16 一块，行优先。相对图把左半（块列 0～cols/2−1）设为调整量、其余 0；
    * 绝对图全部设为该 QP。图只在本项内使用，执行时由驱动拷进命令记录。 */
   if (e->x.qpmap != 0) {
      const unsigned cols = (it->width + e->qpmap_block - 1u) / e->qpmap_block;
      const unsigned rows = (it->height + e->qpmap_block - 1u) / e->qpmap_block;

      e->qpmap_count = cols * rows;
      e->qpmap = (int8_t *)malloc(e->qpmap_count);
      if (e->qpmap == NULL) {
         d12v_enc_step(e, "qpmap_memory", E_OUTOFMEMORY);
         return 0;
      }
      for (unsigned y = 0; y < rows; y++)
         for (unsigned x = 0; x < cols; x++)
            e->qpmap[(size_t)y * cols + x] =
               (int8_t)(e->x.qpmap == 1 ? (x < cols / 2u ? e->x.qpmap_value : 0) : e->x.qpmap_value);
   }
   if (!d12v_enc_step(e, "qi_video_device3",
                      c->vdev->lpVtbl->QueryInterface(c->vdev, &IID_ID3D12VideoDevice3, (void **)&e->vdev3)))
      return 0;
   memset(&ed, 0, sizeof(ed));
   ed.NodeMask = 0;
   ed.Flags = D3D12_VIDEO_ENCODER_FLAG_NONE;
   ed.EncodeCodec = it->codec;
   ed.EncodeProfile = e->prof;
   ed.InputFormat = DXGI_FORMAT_NV12;
   ed.CodecConfiguration = e->cfg;
   ed.MaxMotionEstimationPrecision = D3D12_VIDEO_ENCODER_MOTION_ESTIMATION_PRECISION_MODE_MAXIMUM;
   if (!d12v_enc_step(e, "create_encoder",
                      e->vdev3->lpVtbl->CreateVideoEncoder(e->vdev3, &ed, &IID_ID3D12VideoEncoder, (void **)&e->enc)))
      return 0;
   memset(&hd, 0, sizeof(hd));
   hd.NodeMask = 0;
   hd.Flags = D3D12_VIDEO_ENCODER_HEAP_FLAG_NONE;
   hd.EncodeCodec = it->codec;
   hd.EncodeProfile = e->prof;
   hd.EncodeLevel = e->level;
   hd.ResolutionsListCount = 1;
   hd.pResolutionList = &e->res;
   if (!d12v_enc_step(e, "create_encoder_heap",
                      e->vdev3->lpVtbl->CreateVideoEncoderHeap(e->vdev3, &hd, &IID_ID3D12VideoEncoderHeap,
                                                               (void **)&e->heap)))
      return 0;
   if (!d12v_enc_step(e, "create_input_texture",
                      d12v_tex_create(c->dev, DXGI_FORMAT_NV12, it->width, it->height, 1, D3D12_RESOURCE_FLAG_NONE,
                                      &e->input)))
      return 0;
   /* 重建帧的资源标志照 mesa d3d12_video_buffer.cpp：不支持可读的重建帧布局时只作参考 */
   if (!(e->support_flags & D3D12_VIDEO_ENCODER_SUPPORT_FLAG_READABLE_RECONSTRUCTED_PICTURE_LAYOUT_AVAILABLE))
      rflags = D3D12_RESOURCE_FLAG_VIDEO_ENCODE_REFERENCE_ONLY | D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE;
   e->recon_array = (e->support_flags & D3D12_VIDEO_ENCODER_SUPPORT_FLAG_RECONSTRUCTED_FRAMES_REQUIRE_TEXTURE_ARRAYS) != 0u;
   if (e->recon_array) {
      if (!d12v_enc_step(e, "create_recon_array",
                         d12v_tex_create(c->dev, DXGI_FORMAT_NV12, it->width, it->height, 2, rflags, &e->recon[0])))
         return 0;
   } else {
      for (unsigned s = 0; s < 2u; s++)
         if (!d12v_enc_step(e, "create_recon_texture",
                            d12v_tex_create(c->dev, DXGI_FORMAT_NV12, it->width, it->height, 1, rflags, &e->recon[s])))
            return 0;
   }
   e->bs_cap = ((UINT64)it->width * it->height * 3u / 2u + D12V_VENC_HDR_CAP + 65536u + 65535u) & ~(UINT64)65535u;
   if (FAILED(d12v_venc_bitstream(e)))
      return 0;
   if (!d12v_enc_step(e, "metadata_buffer",
                      d12p_buffer_create(c->dev, D3D12_HEAP_TYPE_DEFAULT, e->md_size != 0u ? e->md_size : 4096u,
                                         D3D12_RESOURCE_FLAG_NONE, &e->md_opaque)) ||
       !d12v_enc_step(e, "resolved_metadata_buffer",
                      d12p_buffer_create(c->dev, D3D12_HEAP_TYPE_DEFAULT, D12V_VENC_RESOLVED_BYTES,
                                         D3D12_RESOURCE_FLAG_NONE, &e->md_resolved)) ||
       !d12v_enc_step(e, "resolved_metadata_upload_buffer",
                      d12p_buffer_create(c->dev, D3D12_HEAP_TYPE_UPLOAD, D12V_VENC_RESOLVED_BYTES,
                                         D3D12_RESOURCE_FLAG_NONE, &e->md_up)) ||
       !d12v_enc_step(e, "resolved_metadata_readback_buffer",
                      d12p_buffer_create(c->dev, D3D12_HEAP_TYPE_READBACK, D12V_VENC_RESOLVED_BYTES,
                                         D3D12_RESOURCE_FLAG_NONE, &e->md_rb)))
      return 0;
   hr = e->md_rb->lpVtbl->Map(e->md_rb, 0, NULL, (void **)&e->md_map);
   if (!d12v_enc_step(e, "resolved_metadata_readback_map", hr))
      return 0;
   hr = d12v_queue_open(c->dev, D3D12_COMMAND_LIST_TYPE_VIDEO_ENCODE, &e->qa);
   if (FAILED(hr))
      return d12v_enc_take_queue(e, &e->qa, "encode_queue", hr);
   hr = d12v_queue_open(c->dev, D3D12_COMMAND_LIST_TYPE_VIDEO_ENCODE, &e->qb);
   if (FAILED(hr))
      return d12v_enc_take_queue(e, &e->qb, "resolve_queue", hr);
   /* 上传用复制队列：输入纹理不带 SIMULTANEOUS_ACCESS，在直接队列上隐式提升到 COPY_DEST（写状态）后
    * 执行完不衰减回 COMMON；复制队列上访问过的资源执行完一律衰减回 COMMON，之后队列 A 才能按
    * COMMON → VIDEO_ENCODE_READ 转换（D3D12 的隐式状态衰减规则） */
   hr = d12v_queue_open(c->dev, D3D12_COMMAND_LIST_TYPE_COPY, &e->cq);
   if (FAILED(hr))
      return d12v_enc_take_queue(e, &e->cq, "upload_queue", hr);
   /* 宿主参数集经 UPLOAD 暂存拷进码流缓冲开头（DEFAULT 堆，CPU 不能直写）。这一
    * 步在 CPU 上等完，之后的编码列表把 COMMON 的码流缓冲隐式提升到
    * VIDEO_ENCODE_WRITE；参数集长度按对齐补零，补零段随拷贝一起进码流缓冲。 */
   e->bs_hdr_start = ((UINT64)e->hdr_bytes + e->bs_align - 1u) / e->bs_align * e->bs_align;
   if (e->hdr_bytes != 0u) {
      uint8_t *map = NULL;

      hr = e->bs_up->lpVtbl->Map(e->bs_up, 0, NULL, (void **)&map);
      if (!d12v_enc_step(e, "bitstream_upload_map", hr))
         return 0;
      memcpy(map, e->hdr, e->hdr_bytes);
      memset(map + e->hdr_bytes, 0, (size_t)(e->bs_hdr_start - e->hdr_bytes));
      e->bs_up->lpVtbl->Unmap(e->bs_up, 0, NULL);
      hr = d12v_venc_bitstream_write(e, e->bs_hdr_start);
      if (FAILED(hr))
         return d12v_enc_take_queue(e, &e->cq, "bitstream_header_copy", hr);
   }
   for (unsigned i = 0; i < D12V_VENC_MAX_FRAMES; i++)
      e->slot_of[i] = -1;
   d12v_line(c, "objects encoder=ok heap=ok recon=%s recon_flags=0x%x bitstream=%llu bytes metadata=%u bytes",
             e->recon_array ? "texture_array" : "separate_textures", (unsigned)rflags, (unsigned long long)e->bs_cap,
             e->md_size);
   return 1;
}

/* ---- 4. 一帧 ----------------------------------------------------------------------- */

/* 重建帧槽 slot 的纹理与子资源号 */
static ID3D12Resource *
d12v_venc_slot_tex(const D12V_ENC *e, int slot)
{
   return e->recon_array ? e->recon[0].res : e->recon[slot].res;
}

static UINT
d12v_venc_slot_sub(const D12V_ENC *e, int slot)
{
   return e->recon_array ? (UINT)slot : 0u;
}

/* 一个转换；sub 为 ALL 时整个资源 */
static void
d12v_venc_barrier(D3D12_RESOURCE_BARRIER *b, ID3D12Resource *res, UINT sub, D3D12_RESOURCE_STATES before,
                  D3D12_RESOURCE_STATES after)
{
   memset(b, 0, sizeof(*b));
   b->Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
   b->Transition.pResource = res;
   b->Transition.Subresource = sub;
   b->Transition.StateBefore = before;
   b->Transition.StateAfter = after;
}

/* 重建帧槽的转换：纹理数组时按这一层的两个平面，否则整个纹理 */
static unsigned
d12v_venc_slot_barriers(const D12V_ENC *e, int slot, D3D12_RESOURCE_STATES after, D3D12_RESOURCE_BARRIER *b)
{
   if (!e->recon_array) {
      d12v_venc_barrier(&b[0], e->recon[slot].res, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_COMMON,
                        after);
      return 1;
   }
   for (UINT p = 0; p < 2u; p++)
      d12v_venc_barrier(&b[p], e->recon[0].res, d12v_pure_subresource(0, (UINT)slot, p, 1, 2), D3D12_RESOURCE_STATE_COMMON,
                        after);
   return 2;
}

/* 把一组转换反过来 */
static void
d12v_venc_reverse(D3D12_RESOURCE_BARRIER *b, unsigned n)
{
   for (unsigned i = 0; i < n; i++) {
      const D3D12_RESOURCE_STATES s = b[i].Transition.StateBefore;

      b[i].Transition.StateBefore = b[i].Transition.StateAfter;
      b[i].Transition.StateAfter = s;
   }
}

/* 解析后的元数据：头 72 字节与第一个子区域 24 字节 */
typedef struct D12V_VENC_MD {
   D3D12_VIDEO_ENCODER_OUTPUT_METADATA m;
   D3D12_VIDEO_ENCODER_FRAME_SUBREGION_METADATA s;
} D12V_VENC_MD;

/* n 字节全是 0xFF */
static int
d12v_venc_all_ff(const void *p, size_t n)
{
   const uint8_t *b = (const uint8_t *)p;

   for (size_t i = 0; i < n; i++)
      if (b[i] != 0xFFu)
         return 0;
   return 1;
}

/* 编一帧。frame 是帧号（显示顺序与解码顺序相同）；is_ref 为 0 时不置 USED_AS_REFERENCE_PICTURE、不给
 * 重建帧；ref_frame 是参考的帧号（-1 = IDR）；frame_num、poc 是这一帧的图像控制。返回 1 = 成功（元数据
 * 不符也算成功，记进 md_bad）；0 = 某一步失败（写进 e->step/e->hr）。 */
static int
d12v_venc_frame(D12V_ENC *e, unsigned frame, int is_ref, int ref_frame, unsigned frame_num, unsigned poc)
{
   D12V_CTX *c = e->c;
   const D12V_VENC_ITEM *it = e->it;
   const int idr = frame == 0u;
   const int ref_slot = ref_frame >= 0 ? e->slot_of[ref_frame] : -1;
   const int cur_slot = is_ref ? (ref_slot == 0 ? 1 : 0) : -1;
   D3D12_VIDEO_ENCODER_PICTURE_CONTROL_CODEC_DATA_H264 pic264;
   D3D12_VIDEO_ENCODER_PICTURE_CONTROL_CODEC_DATA_HEVC pic265;
   D3D12_VIDEO_ENCODER_REFERENCE_PICTURE_DESCRIPTOR_H264 d264;
   D3D12_VIDEO_ENCODER_REFERENCE_PICTURE_DESCRIPTOR_HEVC d265;
   D3D12_VIDEO_ENCODER_PICTURE_CONTROL_CODEC_DATA_H264_REFERENCE_PICTURE_MARKING_OPERATION mmco[3];
   D3D12_VIDEO_ENCODER_PICTURE_CONTROL_CODEC_DATA_H264_REFERENCE_PICTURE_LIST_MODIFICATION_OPERATION l0mods[2];
   UINT list0[1] = { 0 };
   ID3D12Resource *ref_tex[1] = { NULL };
   UINT ref_sub[1] = { 0 };
   D3D12_VIDEO_ENCODER_ENCODEFRAME_INPUT_ARGUMENTS in;
   D3D12_VIDEO_ENCODER_ENCODEFRAME_OUTPUT_ARGUMENTS out;
   D3D12_VIDEO_ENCODER_RESOLVE_METADATA_INPUT_ARGUMENTS rin;
   D3D12_VIDEO_ENCODER_RESOLVE_METADATA_OUTPUT_ARGUMENTS rout;
   D3D12_RESOURCE_BARRIER ba[8], bb[1], bd[1];
   unsigned na = 0, nback = 0;
   UINT64 start = 0, written, avail;
   D12V_VENC_MD md;
   const uint8_t *bs;
   char why[200];
   HRESULT hr;

   if (ref_frame >= 0 && ref_slot < 0) {
      d12v_enc_step(e, "reference_has_no_reconstructed_picture", E_INVALIDARG);
      return 0;
   }
   /* 源图样 → 输入纹理 */
   VpcFillFrame(it->pattern, it->width, it->height, frame, e->src, it->width, e->src + (size_t)it->width * it->height,
                it->width);
   hr = d12v_tex_upload(c->dev, &e->cq, &e->input, 0, e->src);
   if (FAILED(hr))
      return d12v_enc_take_queue(e, &e->cq, "upload_input", hr);

   /* 每一帧的片都写在参数集补零对齐之后：FrameStartOffset 在建对象时已把参数集
    * 经 UPLOAD 暂存拷进码流缓冲开头（DEFAULT 堆，CPU 不能直写），这里取定值 */
   start = e->bs_hdr_start;
   /* 解析后的元数据缓冲先填 0xFF（DEFAULT 堆经 UPLOAD 暂存拷入）：解析之后仍是
    * 0xFF 说明 ResolveEncoderOutputMetadata 没有写这块缓冲，与"写了全 0"（字节
    * 数 0、子区域 0）区分开 */
   hr = d12v_venc_md_prefill(e);
   if (FAILED(hr))
      return d12v_enc_take_queue(e, &e->cq, "resolved_metadata_prefill", hr);

   /* 图像控制：IDR 后全 P，List0 只有一个参考（照 mesa 的 DPB 管理：描述符列出 DPB，List0 存描述符下标） */
   memset(&pic264, 0, sizeof(pic264));
   memset(&pic265, 0, sizeof(pic265));
   memset(&d264, 0, sizeof(d264));
   memset(&d265, 0, sizeof(d265));
   memset(&in, 0, sizeof(in));
   if (e->qpmap_count != 0u) {
      if (e->hevc) {
         pic265.QPMapValuesCount = e->qpmap_count;
         pic265.pRateControlQPMap = e->qpmap;
      } else {
         pic264.QPMapValuesCount = e->qpmap_count;
         pic264.pRateControlQPMap = e->qpmap;
      }
   }
   if (ref_slot >= 0) {
      ref_tex[0] = d12v_venc_slot_tex(e, ref_slot);
      ref_sub[0] = d12v_venc_slot_sub(e, ref_slot);
   }
   if (e->hevc) {
      pic265.FrameType = idr ? D3D12_VIDEO_ENCODER_FRAME_TYPE_HEVC_IDR_FRAME : D3D12_VIDEO_ENCODER_FRAME_TYPE_HEVC_P_FRAME;
      pic265.slice_pic_parameter_set_id = 0;
      pic265.PictureOrderCountNumber = poc;
      if (ref_slot >= 0) {
         d265.ReconstructedPictureResourceIndex = 0;
         d265.IsRefUsedByCurrentPic = TRUE;
         d265.IsLongTermReference = FALSE;
         d265.PictureOrderCountNumber = e->poc_of[ref_frame];
         pic265.List0ReferenceFramesCount = 1;
         pic265.pList0ReferenceFrames = list0;
         pic265.ReferenceFramesReconPictureDescriptorsCount = 1;
         pic265.pReferenceFramesReconPictureDescriptors = &d265;
      }
      in.PictureControlDesc.PictureControlCodecData.DataSize = (UINT)sizeof(pic265);
      in.PictureControlDesc.PictureControlCodecData.pHEVCPicData = &pic265;
   } else {
      pic264.FrameType = idr ? D3D12_VIDEO_ENCODER_FRAME_TYPE_H264_IDR_FRAME : D3D12_VIDEO_ENCODER_FRAME_TYPE_H264_P_FRAME;
      pic264.pic_parameter_set_id = it->pps_id;
      pic264.idr_pic_id = 0;
      pic264.PictureOrderCountNumber = poc;
      pic264.FrameDecodingOrderNumber = frame_num;
      if (ref_slot >= 0) {
         d264.ReconstructedPictureResourceIndex = 0;
         d264.IsLongTermReference = e->x.ltr != 0 ? TRUE : FALSE;
         d264.LongTermPictureIdx = 0u;
         d264.PictureOrderCountNumber = e->poc_of[ref_frame];
         d264.FrameDecodingOrderNumber = e->fn_of[ref_frame];
         pic264.List0ReferenceFramesCount = 1;
         pic264.pList0ReferenceFrames = list0;
         pic264.ReferenceFramesReconPictureDescriptorsCount = 1;
         pic264.pReferenceFramesReconPictureDescriptors = &d264;
      }
      if (e->x.ltr != 0) {
         /* L1T1 LTR/MMCO 序列（同 Chromium D3D12VEA）：
          * IDR：adaptive=1 + MMCO [6:0, 0]（映射到 long_term_reference_flag=1）；
          * P：List0 修改 [{idc=2, ltpn=0}, {idc=3}] + adaptive=1 + MMCO [4:1, 6:0, 0]。 */
         memset(mmco, 0, sizeof(mmco));
         memset(l0mods, 0, sizeof(l0mods));
         pic264.adaptive_ref_pic_marking_mode_flag = 1u;
         if (idr) {
            mmco[0].memory_management_control_operation = 6u;
            mmco[0].long_term_frame_idx = 0u;
            mmco[1].memory_management_control_operation = 0u;
            pic264.RefPicMarkingOperationsCommandsCount = 2u;
            pic264.pRefPicMarkingOperationsCommands = mmco;
         } else {
            l0mods[0].modification_of_pic_nums_idc = 2u;
            l0mods[0].long_term_pic_num = 0u;
            l0mods[1].modification_of_pic_nums_idc = 3u;
            pic264.List0RefPicModificationsCount = 2u;
            pic264.pList0RefPicModifications = l0mods;
            mmco[0].memory_management_control_operation = 4u;
            mmco[0].max_long_term_frame_idx_plus1 = 1u;
            mmco[1].memory_management_control_operation = 6u;
            mmco[1].long_term_frame_idx = 0u;
            mmco[2].memory_management_control_operation = 0u;
            pic264.RefPicMarkingOperationsCommandsCount = 3u;
            pic264.pRefPicMarkingOperationsCommands = mmco;
         }
      }
      in.PictureControlDesc.PictureControlCodecData.DataSize = (UINT)sizeof(pic264);
      in.PictureControlDesc.PictureControlCodecData.pH264PicData = &pic264;
   }
   in.SequenceControlDesc.Flags = D3D12_VIDEO_ENCODER_SEQUENCE_CONTROL_FLAG_NONE;
   in.SequenceControlDesc.IntraRefreshConfig.Mode = D3D12_VIDEO_ENCODER_INTRA_REFRESH_MODE_NONE;
   in.SequenceControlDesc.RateControl = e->rc;
   in.SequenceControlDesc.PictureTargetResolution = e->res;
   in.SequenceControlDesc.SelectedLayoutMode = D3D12_VIDEO_ENCODER_FRAME_SUBREGION_LAYOUT_MODE_FULL_FRAME;
   in.SequenceControlDesc.FrameSubregionsLayoutData = e->layout;
   in.SequenceControlDesc.CodecGopSequence = e->gop;
   in.PictureControlDesc.IntraRefreshFrameIndex = 0;
   in.PictureControlDesc.Flags =
       is_ref ? D3D12_VIDEO_ENCODER_PICTURE_CONTROL_FLAG_USED_AS_REFERENCE_PICTURE : D3D12_VIDEO_ENCODER_PICTURE_CONTROL_FLAG_NONE;
   in.PictureControlDesc.ReferenceFrames.NumTexture2Ds = ref_slot >= 0 ? 1u : 0u;
   in.PictureControlDesc.ReferenceFrames.ppTexture2Ds = ref_slot >= 0 ? ref_tex : NULL;
   /* 每帧一张单独的纹理时 pSubresources 给 NULL，纹理数组时给层号（照 mesa 的 DPB 管理器：NULL 表示
    * "纹理的数组"，非 NULL 表示"纹理数组"） */
   in.PictureControlDesc.ReferenceFrames.pSubresources = ref_slot >= 0 && e->recon_array ? ref_sub : NULL;
   in.pInputFrame = e->input.res;
   in.InputFrameSubresource = 0;
   in.CurrentFrameBitstreamMetadataSize = (UINT)start;
   memset(&out, 0, sizeof(out));
   out.Bitstream.pBuffer = e->bitstream;
   out.Bitstream.FrameStartOffset = start;
   out.ReconstructedPicture.pReconstructedPicture = cur_slot >= 0 ? d12v_venc_slot_tex(e, cur_slot) : NULL;
   out.ReconstructedPicture.ReconstructedPictureSubresource = cur_slot >= 0 ? d12v_venc_slot_sub(e, cur_slot) : 0u;
   out.EncoderOutputMetadata.pBuffer = e->md_opaque;
   out.EncoderOutputMetadata.Offset = 0;

   /* 队列 A：输入 → ENCODE_READ，不透明元数据 → ENCODE_WRITE，参考 → ENCODE_READ，重建帧 → ENCODE_WRITE；
    * EncodeFrame； EncodeFrame 之后同一张列表里全部转回 COMMON（照 mesa
    * d3d12_video_enc.cpp 的屏障；资源不把非 COMMON 的状态带过列表边界——编码队
    * 列之间换列表用非 COMMON 状态时调试层按跨类型使用报 ERROR 990） */
   d12v_venc_barrier(&ba[na++], e->input.res, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_COMMON,
                     D3D12_RESOURCE_STATE_VIDEO_ENCODE_READ);
   d12v_venc_barrier(&ba[na++], e->md_opaque, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_COMMON,
                     D3D12_RESOURCE_STATE_VIDEO_ENCODE_WRITE);
   nback = na;
   if (ref_slot >= 0)
      nback += d12v_venc_slot_barriers(e, ref_slot, D3D12_RESOURCE_STATE_VIDEO_ENCODE_READ, &ba[nback]);
   if (cur_slot >= 0)
      nback += d12v_venc_slot_barriers(e, cur_slot, D3D12_RESOURCE_STATE_VIDEO_ENCODE_WRITE, &ba[nback]);
   hr = d12v_queue_begin(&e->qa);
   if (FAILED(hr))
      return d12v_enc_take_queue(e, &e->qa, "encode_begin", hr);
   e->qa.enc->lpVtbl->ResourceBarrier(e->qa.enc, nback, ba);
   e->qa.enc->lpVtbl->EncodeFrame(e->qa.enc, e->enc, e->heap, &in, &out);
   d12v_venc_reverse(ba, nback);
   e->qa.enc->lpVtbl->ResourceBarrier(e->qa.enc, nback, ba);
   hr = d12v_queue_close_list(&e->qa);
   if (FAILED(hr))
      return d12v_enc_take_queue(e, &e->qa, "encode_close", hr);
   e->qa.queue->lpVtbl->ExecuteCommandLists(e->qa.queue, 1, &e->qa.list);
   e->qa.value++;
   hr = e->qa.queue->lpVtbl->Signal(e->qa.queue, e->qa.fence, e->qa.value);
   if (!d12v_enc_step(e, "encode_signal", hr))
      return 0;

   /* 队列 B：等队列 A；不透明元数据 COMMON → ENCODE_READ；ResolveEncoderOutputMetadata
    * 把解析结果写进 COMMON 状态的解析缓冲（隐式提升到 VIDEO_ENCODE_WRITE，解析
    * 完衰减回 COMMON）；不透明元数据转回 COMMON */
   memset(&rin, 0, sizeof(rin));
   rin.EncoderCodec = it->codec;
   rin.EncoderProfile = e->prof;
   rin.EncoderInputFormat = DXGI_FORMAT_NV12;
   rin.EncodedPictureEffectiveResolution = e->res;
   rin.HWLayoutMetadata.pBuffer = e->md_opaque;
   rin.HWLayoutMetadata.Offset = 0;
   memset(&rout, 0, sizeof(rout));
   rout.ResolvedLayoutMetadata.pBuffer = e->md_resolved;
   rout.ResolvedLayoutMetadata.Offset = 0;
   d12v_venc_barrier(&bb[0], e->md_opaque, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_COMMON,
                     D3D12_RESOURCE_STATE_VIDEO_ENCODE_READ);
   d12v_venc_barrier(&bd[0], e->md_opaque, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_VIDEO_ENCODE_READ,
                     D3D12_RESOURCE_STATE_COMMON);
   /* 队列 A 已执行并信号：这里起的失败出口先在 CPU 上等 qa.fence 到 qa.value（上限 D12V_WAIT_MS，
    * 超时把设备记为须重建），再返回，调用方随后释放的对象不再被队列 A 引用 */
   hr = d12v_queue_begin(&e->qb);
   if (FAILED(hr)) {
      (void)d12v_queue_wait_value(&e->qa, e->qa.value, "encode_wait_after_resolve_failure");
      return d12v_enc_take_queue(e, &e->qb, "resolve_begin", hr);
   }
   e->qb.enc->lpVtbl->ResourceBarrier(e->qb.enc, 1, bb);
   e->qb.enc->lpVtbl->ResolveEncoderOutputMetadata(e->qb.enc, &rin, &rout);
   e->qb.enc->lpVtbl->ResourceBarrier(e->qb.enc, 1, bd);
   hr = e->qb.queue->lpVtbl->Wait(e->qb.queue, e->qa.fence, e->qa.value);
   if (!d12v_enc_step(e, "resolve_wait", hr)) {
      (void)d12v_queue_wait_value(&e->qa, e->qa.value, "encode_wait_after_resolve_failure");
      return 0;
   }
   hr = d12v_queue_finish(&e->qb);
   if (FAILED(hr)) {
      (void)d12v_queue_wait_value(&e->qa, e->qa.value, "encode_wait_after_resolve_failure");
      return d12v_enc_take_queue(e, &e->qb, "resolve_execute", hr);
   }

   /* 解析后的元数据与这一帧的码流一起从 DEFAULT 堆拷进常驻映射的回读暂存再读
    * （码流整段拷出，元数据给不出字节数时诊断行看码流开头） */
   hr = d12v_venc_frame_readout(e);
   if (FAILED(hr))
      return d12v_enc_take_queue(e, &e->cq, "frame_readout", hr);
   memcpy(&md, e->md_map, sizeof(md));
   written = md.m.EncodedBitstreamWrittenBytesCount;
   e->avg_qp[frame] = md.m.EncodeStats.AverageQP;
   why[0] = '\0';
   avail = e->bs_cap - start;
   bs = e->bs_map + start;
   if (d12v_venc_all_ff(&md, sizeof(md))) {
      /* 解析没有写缓冲：码流里有没有片由 bitstream_first_bytes 给出，便于区分编码与解析哪一步没做 */
      written = 0;
      snprintf(why, sizeof(why), "frame=%u resolved_metadata_not_written (buffer still 0xFF after ResolveEncoderOutputMetadata) "
               "bitstream_first_bytes=%02x%02x%02x%02x%02x%02x", frame, bs[0], bs[1], bs[2], bs[3], bs[4], bs[5]);
   } else if (md.m.EncodeErrorFlags != 0u || written == 0u || md.m.WrittenSubregionsCount != 1u || md.s.bSize != written ||
       md.s.bStartOffset != 0u)
      snprintf(why, sizeof(why), "frame=%u error_flags=0x%llx bytes=%llu subregions=%llu bSize=%llu bStartOffset=%llu", frame,
               (unsigned long long)md.m.EncodeErrorFlags, (unsigned long long)written,
               (unsigned long long)md.m.WrittenSubregionsCount, (unsigned long long)md.s.bSize,
               (unsigned long long)md.s.bStartOffset);
   if (why[0] != '\0') {
      if (e->md_bad++ == 0u)
         snprintf(e->md_first, sizeof(e->md_first), "%s", why);
      if (e->md_bad <= D12V_VENC_LINES)
         d12v_line(c, "metadata_mismatch %s", why);
   } else {
      /* 元数据相符时才取统计字段：解析失败的缓冲仍是 0xFF，字段是垃圾 */
      e->intra_of[frame] = md.m.EncodeStats.IntraCodingUnitsCount;
      e->inter_of[frame] = md.m.EncodeStats.InterCodingUnitsCount;
      e->skip_of[frame] = md.m.EncodeStats.SkipCodingUnitsCount;
      e->me_x_of[frame] = md.m.EncodeStats.AverageMotionEstimationXDirection;
      e->me_y_of[frame] = md.m.EncodeStats.AverageMotionEstimationYDirection;
   }
   if (why[0] == '\0' && e->x.ltr != 0 && written <= avail) {
      char swhy[160] = "";

      if (!d12v_pure_h264_check_ltr_slice(bs, (size_t)written, it->log2_fn_m4, it->poc_type, it->log2_poc_m4, idr,
                                          idr ? -1 : 0, idr ? 0 : 1, swhy, sizeof(swhy))) {
         if (e->ltr_bad++ == 0u)
            snprintf(e->ltr_first, sizeof(e->ltr_first), "frame=%u %s", frame, swhy);
         if (e->ltr_bad <= D12V_VENC_LINES)
            d12v_line(c, "ltr_slice_mismatch frame=%u %s", frame, swhy);
      }
   }
   if (frame == 0u || why[0] != '\0' || it->nonref >= 0)
      d12v_line(c, "frame=%u type=%s ref=%d ref_frame=%d frame_num=%u poc=%u start=%llu bytes=%llu avg_qp=%llu "
                   "subregions=%llu bSize=%llu bStartOffset=%llu error_flags=0x%llx",
                frame, idr ? "IDR" : "P", is_ref, ref_frame, frame_num, poc, (unsigned long long)start,
                (unsigned long long)written, (unsigned long long)md.m.EncodeStats.AverageQP,
                (unsigned long long)md.m.WrittenSubregionsCount, (unsigned long long)md.s.bSize,
                (unsigned long long)md.s.bStartOffset, (unsigned long long)md.m.EncodeErrorFlags);

   /* 这一帧的码流接到整段码流之后：第 0 帧先接不带补零的参数集 */
   if (written > avail || e->stream_bytes + e->hdr_bytes + written > e->stream_cap) {
      d12v_enc_step(e, "bitstream_capacity", E_OUTOFMEMORY);
      return 0;
   }
   if (idr) {
      memcpy(e->stream, e->hdr, e->hdr_bytes);
      e->stream_bytes = e->hdr_bytes;
   }
   memcpy(e->stream + e->stream_bytes, bs, (size_t)written);
   e->stream_bytes += (size_t)written;
   e->frame_bytes[frame] = written + (idr ? e->hdr_bytes : 0u);
   e->slot_of[frame] = cur_slot;
   e->fn_of[frame] = frame_num;
   e->poc_of[frame] = poc;
   return 1;
}

/* ---- 6. 解码回读 ------------------------------------------------------------------- */

/* 一项的比对状态 */
typedef struct D12V_VENC_RUN {
   D12V_CTX *c;
   const D12V_ENC *e;
   D12V_DEC *d;
   const D12V_H264_PLAN *plan; /* H.264 的帧计划；HEVC 为 NULL */
   uint8_t *buf;               /* 一层的读回 */
   uint8_t *ref;               /* 参照帧（紧凑排列的 NV12） */
   uint8_t *ru, *rv, *gu, *gv; /* 参照与读回的 U、V 平面（拆开交织） */
   unsigned compared;
   double min_psnr[3];
   unsigned min_frame[3];
   unsigned bad;               /* 低于下限的帧数 */
   char first[240];
   unsigned order_bad;         /* frame_num 或 POC 与计划不同的帧数 */
   char order_first[160];
   char broken[200];           /* 探针自己的数据不成立 */
   int failed;                 /* 解码或读回失败（写在 d->step） */
} D12V_VENC_RUN;

/* 读回一帧，与参照比三个平面的 PSNR；H.264 另核 frame_num 与 POC。返回 1 = 继续。 */
static int
d12v_venc_compare(D12V_VENC_RUN *r, unsigned index, UINT layer, int has_order, unsigned frame_num, int poc)
{
   const D12V_VENC_ITEM *it = r->e->it;
   const unsigned w = it->width, h = it->height, cw = w / 2u, ch = h / 2u;
   const uint8_t *uv;
   double psnr[3], floor;
   size_t rb0, rb1;

   if (index >= it->frames) {
      snprintf(r->broken, sizeof(r->broken), "the decoder produced frame %u of a %u-frame stream", index, it->frames);
      return 0;
   }
   if (FAILED(d12v_dec_read(r->d, layer, r->buf))) {
      r->failed = 1;
      return 0;
   }
   rb0 = (size_t)r->d->lay.row_bytes[0];
   rb1 = (size_t)r->d->lay.row_bytes[1];
   uv = d12v_dec_uv(r->d, r->buf);
   VpcFillFrame(it->pattern, w, h, index, r->ref, w, r->ref + (size_t)w * h, w);
   for (unsigned y = 0; y < ch; y++)
      for (unsigned x = 0; x < cw; x++) {
         r->ru[(size_t)y * cw + x] = r->ref[(size_t)w * h + (size_t)y * w + 2u * x];
         r->rv[(size_t)y * cw + x] = r->ref[(size_t)w * h + (size_t)y * w + 2u * x + 1u];
         r->gu[(size_t)y * cw + x] = uv[(size_t)y * rb1 + 2u * x];
         r->gv[(size_t)y * cw + x] = uv[(size_t)y * rb1 + 2u * x + 1u];
      }
   psnr[0] = VpcPsnr(r->ref, w, r->buf, rb0, w, h);
   psnr[1] = VpcPsnr(r->ru, cw, r->gu, cw, cw, ch);
   psnr[2] = VpcPsnr(r->rv, cw, r->gv, cw, cw, ch);
   if (it->cbr)
      floor = d12v_pure_avgqp_floor(it->pattern, r->e->avg_qp[index]);
   else if (r->e->x.qpmap != 0)
      /* QP 图项按这一帧 AverageQP 所在档的编码质量下限再放宽 3 dB */
      floor = d12v_pure_avgqp_floor(it->pattern, r->e->avg_qp[index]) - 3.0;
   else
      floor = d12v_pure_psnr_floor(it->pattern, r->e->x.qp);
   for (unsigned p = 0; p < 3u; p++)
      if (r->compared == 0u || psnr[p] < r->min_psnr[p]) {
         r->min_psnr[p] = psnr[p];
         r->min_frame[p] = index;
      }
   r->compared++;
   if (psnr[0] < floor || psnr[1] < floor || psnr[2] < floor) {
      if (r->bad++ == 0u) {
         const unsigned p = psnr[0] < floor ? 0u : psnr[1] < floor ? 1u : 2u;

         /* 低于下限的读数写三位小数：两位小数时，紧贴下限的读数（例如 17.996）会显示成与下限相同的值 */
         snprintf(r->first, sizeof(r->first), "frame=%u plane=%c psnr=%.3f floor=%.0f avg_qp=%llu (y=%.2f u=%.2f v=%.2f)",
                  index, "yuv"[p], psnr[p], floor, (unsigned long long)r->e->avg_qp[index], psnr[0], psnr[1], psnr[2]);
      }
      if (r->bad <= D12V_VENC_LINES) {
         /* 三个平面的平均值（源图样 / 读回），区分整体偏移与局部失真 */
         double m[6] = { 0, 0, 0, 0, 0, 0 };

         for (unsigned y = 0; y < h; y++)
            for (unsigned x = 0; x < w; x++) {
               m[0] += r->ref[(size_t)y * w + x];
               m[1] += r->buf[(size_t)y * rb0 + x];
            }
         for (size_t i = 0; i < (size_t)cw * ch; i++) {
            m[2] += r->ru[i];
            m[3] += r->gu[i];
            m[4] += r->rv[i];
            m[5] += r->gv[i];
         }
         d12v_line(r->c, "psnr_below_floor frame=%u layer=%u y=%.2f u=%.2f v=%.2f floor=%.0f avg_qp=%llu mean y=%.2f/%.2f "
                         "u=%.2f/%.2f v=%.2f/%.2f (source/decoded)",
                   index, layer, psnr[0], psnr[1], psnr[2], floor, (unsigned long long)r->e->avg_qp[index],
                   m[0] / ((double)w * h), m[1] / ((double)w * h), m[2] / ((double)cw * ch), m[3] / ((double)cw * ch),
                   m[4] / ((double)cw * ch), m[5] / ((double)cw * ch));
      }
   }
   if (has_order && r->plan != NULL) {
      const D12V_H264_PLAN *p = &r->plan[index];
      const int same = frame_num == p->frame_num && poc == (int)p->poc;

      if (it->nonref >= 0)
         d12v_line(r->c, "decoded frame=%u frame_num=%u poc=%d want %u/%u%s psnr y=%.2f u=%.2f v=%.2f", index, frame_num,
                   poc, p->frame_num, p->poc, p->ref ? "" : " (non-reference)", psnr[0], psnr[1], psnr[2]);
      if (!same && r->order_bad++ == 0u)
         snprintf(r->order_first, sizeof(r->order_first), "frame=%u frame_num=%u poc=%d want %u/%u", index, frame_num, poc,
                  p->frame_num, p->poc);
   }
   return 1;
}

/* H.264：d12v_h264_walk 的回调 */
static int
d12v_venc_h264_visit(void *ctx, const D12V_H264_PIC *p)
{
   D12V_VENC_RUN *r = (D12V_VENC_RUN *)ctx;
   D12V_DEC_FRAME f;

   memset(&f, 0, sizeof(f));
   f.pic = &p->pic;
   f.pic_bytes = (UINT)sizeof(p->pic);
   f.qm = &p->qm;
   f.qm_bytes = (UINT)sizeof(p->qm);
   f.slices = p->slices;
   f.slice_bytes = (UINT)(p->slice_count * sizeof(DXVA_Slice_H264_Short));
   f.stream = p->data;
   f.stream_bytes = p->bytes;
   f.layer = p->layer;
   if (FAILED(d12v_dec_frame(r->d, &f))) {
      r->failed = 1;
      return 0;
   }
   return d12v_venc_compare(r, p->index, p->layer, 1, p->pic.frame_num, p->pic.CurrFieldOrderCnt[0]);
}

/* HEVC 一个片段的片头：按解析结果重试，显式参考集要先知道位数与参考集合的项数（照 vdecvecgen_hevc.h
 * 的 VdvhParseSlice） */
static int
d12v_venc_hevc_slice(const uint8_t *data, size_t bytes, uint8_t *rbsp, size_t cap, const HPHE_SPS *sps,
                     const HPHE_PPS *pps, HPHE_SLICE *s, HPHE_ERR *err)
{
   uint32_t num_delta = 0, nbits = 0;

   for (int t = 0; t < 3; t++) {
      const int rc = HpheSliceParse(data, bytes, rbsp, cap, sps, pps, num_delta, nbits, s, err);

      if (rc == HPHE_OK)
         return HPHE_OK;
      if (err->Code == HPHE_ERR_SYNTAX && err->Field != NULL && strcmp(err->Field, "ucNumDeltaPocsOfRefRpsIdx") == 0 &&
          num_delta != s->NumDeltaRef) {
         num_delta = s->NumDeltaRef;
         continue;
      }
      if (err->Code == HPHE_ERR_SYNTAX && err->Field != NULL &&
          strcmp(err->Field, "wNumBitsForShortTermRPSInSlice") == 0 && nbits != s->StRpsBits) {
         nbits = s->StRpsBits;
         if (num_delta == 0u && s->InterRefPicSetPredictionFlag != 0u)
            num_delta = s->NumDeltaRef;
         continue;
      }
      return rc;
   }
   return HPHE_ERR_SYNTAX;
}

/* HEVC 的一帧：VCL NAL 的下标范围与第一个片段的片头 */
typedef struct D12V_HEVC_AU {
   uint32_t start, count;
   HPHE_SLICE first;
} D12V_HEVC_AU;

/* HEVC 的整段码流：按 vdecprobe_hevc.h 的纯逻辑逐帧推 POC（HphePocDerive）、按片头的短期参考集整理
 * DPB 并推参考集（HpheRpsDerive）、取 DPB 不用的最小层号作输出层、填 DXVA（HpheFillPicParams，两个
 * 位数字段照 vdecvecgen_hevc.h 的 VdvhParseSegment）、把这一帧的片排成这一帧的码流（HphePackSlices），
 * 经公共解码路径解码并比对。返回 1 = 走完或比对要求停止；0 = 码流解析失败（why 写原因）。 */
static int
d12v_venc_hevc_walk(D12V_VENC_RUN *r, const uint8_t *data, size_t bytes, char *why, size_t cap)
{
   const uint32_t nal_cap = r->e->it->frames * 4u + 8u;
   HPHE_NAL *nals = (HPHE_NAL *)calloc(nal_cap, sizeof(*nals));
   D12V_HEVC_AU *aus = (D12V_HEVC_AU *)calloc(r->e->it->frames + 1u, sizeof(*aus));
   HPHE_SPS *sps = (HPHE_SPS *)calloc(1, sizeof(*sps));
   HPHE_PPS *pps = (HPHE_PPS *)calloc(1, sizeof(*pps));
   uint8_t *rbsp = (uint8_t *)malloc(bytes + 16u);
   uint8_t *pack = (uint8_t *)malloc(bytes + 64u);
   DXVA_Slice_HEVC_Short *sl = (DXVA_Slice_HEVC_Short *)calloc(HPHE_MAX_SLICES, sizeof(*sl));
   uint32_t count = 0, si = 0, pi = 0, nau = 0;
   HPHE_POC_STATE pst;
   HPHE_DPB dpb;
   HPHE_ERR err;
   int ret = 1;

   memset(&pst, 0, sizeof(pst));
   HpheDpbClear(&dpb);
   if (nals == NULL || aus == NULL || sps == NULL || pps == NULL || rbsp == NULL || pack == NULL || sl == NULL) {
      snprintf(why, cap, "out of memory for a %zu-byte stream", bytes);
      ret = 0;
   } else if (HpheSplitAnnexB(data, bytes, nals, nal_cap, &count, &err) != HPHE_OK) {
      snprintf(why, cap, "split failed at %s (%u)", err.Field != NULL ? err.Field : "?", (unsigned)err.Value);
      ret = 0;
   } else if (!HpheFindParamSet(nals, count, &si, &pi)) {
      snprintf(why, cap, "the stream has no SPS or PPS");
      ret = 0;
   } else if (HpheParseSpsNal(data + nals[si].Header, nals[si].End - nals[si].Header, rbsp, bytes + 16u, sps, &err) !=
              HPHE_OK) {
      snprintf(why, cap, "SPS parse failed at %s (%u)", err.Field != NULL ? err.Field : "?", (unsigned)err.Value);
      ret = 0;
   } else if (HpheParsePpsNal(data + nals[pi].Header, nals[pi].End - nals[pi].Header, rbsp, bytes + 16u, pps, &err) !=
              HPHE_OK) {
      snprintf(why, cap, "PPS parse failed at %s (%u)", err.Field != NULL ? err.Field : "?", (unsigned)err.Value);
      ret = 0;
   }
   /* 按 first_slice_segment_in_pic_flag 把 VCL NAL 分成帧 */
   for (uint32_t i = 0; ret && i < count; i++) {
      const uint32_t t = nals[i].Type;
      HPHE_SLICE s;

      if (!(t <= 9u || (t >= 16u && t <= 21u)))
         continue;
      if (d12v_venc_hevc_slice(data + nals[i].Header, nals[i].End - nals[i].Header, rbsp, bytes + 16u, sps, pps, &s,
                               &err) != HPHE_OK) {
         snprintf(why, cap, "NAL %u (type %u) slice header failed at %s (%u)", i, t, err.Field != NULL ? err.Field : "?",
                  (unsigned)err.Value);
         ret = 0;
         break;
      }
      if (s.FirstSliceSegmentInPicFlag) {
         if (nau >= r->e->it->frames + 1u) {
            snprintf(why, cap, "more than %u pictures in the stream", r->e->it->frames);
            ret = 0;
            break;
         }
         aus[nau].start = i;
         aus[nau].count = 1;
         aus[nau].first = s;
         nau++;
      } else if (nau != 0u) {
         aus[nau - 1u].count++;
      }
   }
   for (uint32_t a = 0; ret && a < nau && !r->failed && r->broken[0] == '\0'; a++) {
      const HPHE_SLICE *s = &aus[a].first;
      const uint32_t t0 = nals[aus[a].start].Type;
      const int is_ref = (t0 & 1u) || t0 == 16u || t0 == 17u || t0 == 19u || t0 == 21u;
      HPHE_DPB keep;
      HPHE_REF_SET set;
      DXVA_PicParams_HEVC pic;
      DXVA_Qmatrix_HEVC qm;
      D12V_DEC_FRAME f;
      uint32_t used[HPHE_MAX_REF_LIST];
      size_t packed = 0;
      int32_t poc = 0;
      int layer;

      if (HphePocDerive(sps, s, &pst, &poc, &err) != HPHE_OK) {
         snprintf(why, cap, "picture %u: POC failed at %s", a, err.Field != NULL ? err.Field : "?");
         ret = 0;
         break;
      }
      HphePocUpdate(&pst, s, poc);
      /* DPB 只留这一帧的短期参考集列出的图（8.3.2：不在参考集里的图不再作参考）；IDR 清空 */
      HpheDpbClear(&keep);
      for (uint32_t k = 0; !s->IdrPicFlag && k < dpb.Count; k++) {
         int listed = 0;

         for (uint32_t j = 0; j < s->ShortTermRps.NumNegative; j++)
            listed |= dpb.Pic[k].Poc == poc + s->ShortTermRps.DeltaPocS0[j];
         for (uint32_t j = 0; j < s->ShortTermRps.NumPositive; j++)
            listed |= dpb.Pic[k].Poc == poc + s->ShortTermRps.DeltaPocS1[j];
         if (listed)
            keep.Pic[keep.Count++] = dpb.Pic[k];
      }
      dpb = keep;
      if (HpheRpsDerive(sps, s, poc, &dpb, &set, &err) != HPHE_OK) {
         snprintf(why, cap, "picture %u: reference set failed at %s (%u)", a, err.Field != NULL ? err.Field : "?",
                  (unsigned)err.Value);
         ret = 0;
         break;
      }
      for (uint32_t k = 0; k < dpb.Count; k++)
         used[k] = dpb.Pic[k].Surface;
      layer = d12v_pure_free_layer(used, dpb.Count, r->d->layers);
      if (layer < 0) {
         snprintf(why, cap, "picture %u: no free layer among %u", a, r->d->layers);
         ret = 0;
         break;
      }
      if (HpheFillPicParams(sps, pps, s, (uint32_t)layer, &set, poc, a, &pic, &err) != HPHE_OK) {
         snprintf(why, cap, "picture %u: DXVA parameters failed at %s", a, err.Field != NULL ? err.Field : "?");
         ret = 0;
         break;
      }
      pic.wNumBitsForShortTermRPSInSlice =
          (USHORT)(s->ShortTermRefPicSetSpsFlag ? HpheCeilLog2(sps->NumShortTermRps) : s->StRpsBits);
      pic.ucNumDeltaPocsOfRefRpsIdx = (UCHAR)(s->InterRefPicSetPredictionFlag ? s->NumDeltaRef : 0u);
      if (HphePicParamsCheck(&pic, &err) != HPHE_OK) {
         snprintf(why, cap, "picture %u: DXVA parameters do not check at %s (%u)", a, err.Field != NULL ? err.Field : "?",
                  (unsigned)err.Value);
         ret = 0;
         break;
      }
      if (aus[a].count > HPHE_MAX_SLICES ||
          HphePackSlices(data, bytes, nals + aus[a].start, aus[a].count, pack, bytes + 64u, sl, HPHE_MAX_SLICES, &packed,
                         &err) != HPHE_OK) {
         snprintf(why, cap, "picture %u: packing %u slice(s) failed at %s", a, aus[a].count,
                  err.Field != NULL ? err.Field : "?");
         ret = 0;
         break;
      }
      memset(&f, 0, sizeof(f));
      f.pic = &pic;
      f.pic_bytes = (UINT)sizeof(pic);
      if (HpheScalingSelect(sps, pps, NULL) != NULL) {
         HpheFillQmatrix(sps, pps, &qm);
         f.qm = &qm;
         f.qm_bytes = (UINT)sizeof(qm);
      }
      f.slices = sl;
      f.slice_bytes = (UINT)(aus[a].count * sizeof(DXVA_Slice_HEVC_Short));
      f.stream = pack;
      f.stream_bytes = (UINT)packed;
      f.layer = (UINT)layer;
      if (FAILED(d12v_dec_frame(r->d, &f))) {
         r->failed = 1;
         break;
      }
      if (!d12v_venc_compare(r, a, (UINT)layer, 0, 0u, poc))
         break;
      if (is_ref && HpheDpbAdd(&dpb, (uint32_t)layer, poc, 0u, &err) != HPHE_OK) {
         snprintf(why, cap, "picture %u: DPB full (%u)", a, dpb.Count);
         ret = 0;
         break;
      }
   }
   free(sl);
   free(pack);
   free(rbsp);
   free(pps);
   free(sps);
   free(aus);
   free(nals);
   return ret;
}

/* 整段码流在同一适配器上解码回读，逐帧比 PSNR */
static void
d12v_venc_decode(D12V_ENC *e, const D12V_H264_PLAN *plan)
{
   D12V_CTX *c = e->c;
   const D12V_VENC_ITEM *it = e->it;
   const GUID *profile = e->hevc ? &D3D12_VIDEO_DECODE_PROFILE_HEVC_MAIN : &D3D12_VIDEO_DECODE_PROFILE_H264;
   const UINT cw = e->hevc ? d12v_pure_hevc_coded(it->width, e->block) : (it->width + 15u) & ~15u;
   const UINT ch = e->hevc ? d12v_pure_hevc_coded(it->height, e->block) : (it->height + 15u) & ~15u;
   const size_t w = it->width, h = it->height;
   D12V_DEC d;
   D12V_VENC_RUN r;
   char why[240];
   int rc, ok = 1;

   memset(&r, 0, sizeof(r));
   r.c = c;
   r.e = e;
   r.d = &d;
   r.plan = plan;
   rc = d12v_dec_open(c, profile, DXGI_FORMAT_NV12, cw, ch, D12V_DEC_LAYERS_AVC, e->stream_bytes + 64u, &d);
   if (rc != D12V_DEC_OK) {
      d12v_line(c, "decode_open rc=%d size=%ux%u support=0x%x config=0x%x tier=%u step=%s hr=0x%08lx", rc, cw, ch,
                (unsigned)d.support.SupportFlags, (unsigned)d.support.ConfigurationFlags, (unsigned)d.support.DecodeTier,
                d.step != NULL ? d.step : "decode_support", (unsigned long)d.hr);
      d12v_reject(c, d.step != NULL ? d.step : "decode_support", d.step != NULL ? d.hr : E_FAIL);
      d12v_dec_close(&d);
      return;
   }
   r.buf = (uint8_t *)malloc((size_t)d.lay.packed_bytes);
   r.ref = (uint8_t *)malloc(w * h * 3u / 2u);
   r.ru = (uint8_t *)malloc(w * h / 4u);
   r.rv = (uint8_t *)malloc(w * h / 4u);
   r.gu = (uint8_t *)malloc(w * h / 4u);
   r.gv = (uint8_t *)malloc(w * h / 4u);
   why[0] = '\0';
   if (r.buf == NULL || r.ref == NULL || r.ru == NULL || r.rv == NULL || r.gu == NULL || r.gv == NULL)
      snprintf(r.broken, sizeof(r.broken), "out of memory for the readback");
   else if (e->hevc)
      ok = d12v_venc_hevc_walk(&r, e->stream, e->stream_bytes, why, sizeof(why));
   else
      ok = d12v_h264_walk(e->stream, e->stream_bytes, d.layers, d12v_venc_h264_visit, &r, why, sizeof(why));
   d12v_line(c, "decoded size=%ux%u layers=%u frames=%u/%u psnr_min y=%.2f(frame %u) u=%.2f(frame %u) v=%.2f(frame %u) "
                "floor=%s below_floor=%u order_mismatch=%u",
             cw, ch, d.layers, r.compared, it->frames, r.min_psnr[0], r.min_frame[0], r.min_psnr[1], r.min_frame[1],
             r.min_psnr[2], r.min_frame[2],
             it->cbr ? "per_frame_average_qp" : e->x.qpmap != 0 ? "per_frame_average_qp_minus_3" : "33", r.bad,
             r.order_bad);
   if (!ok)
      d12v_fail(c, "step=decode_parse %s", why);
   else if (r.broken[0] != '\0')
      d12v_fail(c, "step=decode_readback %s", r.broken);
   else if (r.failed || d.step != NULL) {
      d12v_line(c, "decode step=%s hr=0x%08lx", d.step != NULL ? d.step : "?", (unsigned long)d.hr);
      d12v_reject(c, d.step != NULL ? d.step : "decode", d.step != NULL ? d.hr : E_FAIL);
   } else if (r.compared != it->frames)
      d12v_fail(c, "step=decode decoded %u of %u frames", r.compared, it->frames);
   /* PSNR 下限是编码质量的期望：D3D12 与 H.264、HEVC 规范都不规定编码质量，按本驱动的取值判 */
   if (r.bad != 0u)
      d12v_own(c, 0, "psnr_below_floor frames=%u first %s", r.bad, r.first);
   if (r.order_bad != 0u)
      d12v_fail(c, "frame_num/POC differ from the plan in %u frame(s), first %s", r.order_bad, r.order_first);
   free(r.gv);
   free(r.gu);
   free(r.rv);
   free(r.ru);
   free(r.ref);
   free(r.buf);
   d12v_dec_close(&d);
}

/* ---- 一项 -------------------------------------------------------------------------- */

/* 同配置不带图编一帧，返回这一帧的字节数（含参数集）；0 = 没编成。QP 图的两项用它核对
 * "带图的第一帧小于不带图的第一帧"。调用前 codec 已确认报出，这里不再查一遍。 */
static UINT64
d12v_venc_plain_first(D12V_CTX *c, const D12V_VENC_ITEM *it, const D12V_VENC_EXTRA *x)
{
   D12V_VENC_EXTRA plain = *x;
   D12V_ENC *e;
   UINT64 bytes = 0;

   plain.qpmap = 0;
   plain.qpmap_value = 0;
   plain.expect_avg_qp = 0;
   e = (D12V_ENC *)calloc(1, sizeof(*e));
   if (e == NULL) {
      d12v_fail(c, "step=host_memory (%zu bytes)", sizeof(*e));
      return 0;
   }
   e->c = c;
   e->it = it;
   e->x = plain;
   e->hevc = it->codec == D3D12_VIDEO_ENCODER_CODEC_HEVC;
   d12v_venc_describe(e);
   d12v_line(c, "plain_reference codec=%s: the same item without a QP map, one frame", e->hevc ? "HEVC" : "H264");
   if (!(d12v_venc_config(e) && d12v_venc_support(e) && d12v_venc_headers(e))) {
      /* 配置、支持或参数集的一步已写原因（SKIP 或 FAIL），这里不再重复 */
   } else if (!d12v_venc_open(e)) {
      d12v_line(c, "plain_reference step=%s hr=0x%08lx", e->step != NULL ? e->step : "open", (unsigned long)e->hr);
   } else if (!d12v_venc_frame(e, 0, 1, -1, 0, 0)) {
      d12v_line(c, "plain_reference step=%s hr=0x%08lx", e->step != NULL ? e->step : "encode_frame",
                (unsigned long)e->hr);
   } else {
      bytes = e->frame_bytes[0];
   }
   d12v_venc_close(e);
   free(e);
   d12v_line(c, "plain_reference bytes=%llu", (unsigned long long)bytes);
   return bytes;
}

/* QP 图项的本驱动取值：每帧 AverageQP 与第一帧的字节数。平均 QP 由编码核按配置块调整后
 * 给出，字节数的对照帧由 d12v_venc_plain_first 编出。 */
static void
d12v_venc_judge_qpmap(D12V_CTX *c, const D12V_ENC *e)
{
   const D12V_VENC_ITEM *it = e->it;
   unsigned bad = 0, first_frame = 0;
   UINT64 first_qp = 0;

   for (unsigned i = 0; i < it->frames; i++) {
      d12v_line(c, "qpmap frame=%u type=%s avg_qp=%llu want=%u bytes=%llu", i, i == 0u ? "IDR" : "P",
                (unsigned long long)e->avg_qp[i], e->x.expect_avg_qp, (unsigned long long)e->frame_bytes[i]);
      if (e->avg_qp[i] != e->x.expect_avg_qp && bad++ == 0u) {
         first_frame = i;
         first_qp = e->avg_qp[i];
      }
   }
   d12v_own(c, bad == 0u, "AverageQP differs in %u frame(s): first frame=%u avg_qp=%llu want=%u", bad, first_frame,
            (unsigned long long)first_qp, e->x.expect_avg_qp);
   if (e->qpmap_plain_bytes != 0u)
      d12v_own(c, e->frame_bytes[0] < e->qpmap_plain_bytes,
               "frame=0 bytes=%llu is not below the same frame without a QP map (%llu)",
               (unsigned long long)e->frame_bytes[0], (unsigned long long)e->qpmap_plain_bytes);
}

/* 统计项的本驱动取值：IDR 帧的帧内块数等于宏块数（H.264）、帧间块数为 0（两种标准），
 * H.264 的 P 帧两项之和等于宏块数、跳过块数与两个运动矢量均值为 0，HEVC 的 IDR 帧帧内
 * 块数大于 0。每帧的明细行写 AverageQP、两项计数与字节数。 */
static void
d12v_venc_judge_stats(D12V_CTX *c, const D12V_ENC *e)
{
   const D12V_VENC_ITEM *it = e->it;
   const UINT64 blocks = (UINT64)((it->width + 15u) / 16u) * ((it->height + 15u) / 16u);
   char first[200] = "";
   unsigned bad = 0;

   for (unsigned i = 0; i < it->frames; i++) {
      const UINT64 intra = e->intra_of[i], inter = e->inter_of[i];
      int frame_bad = 0;

      d12v_line(c, "stats frame=%u type=%s intra=%llu inter=%llu skip=%llu me_x=%llu me_y=%llu avg_qp=%llu bytes=%llu",
                i, i == 0u ? "IDR" : "P", (unsigned long long)intra, (unsigned long long)inter,
                (unsigned long long)e->skip_of[i], (unsigned long long)e->me_x_of[i],
                (unsigned long long)e->me_y_of[i], (unsigned long long)e->avg_qp[i],
                (unsigned long long)e->frame_bytes[i]);
      if (i == 0u)
         frame_bad = inter != 0u || (e->hevc ? intra == 0u : intra != blocks);
      else if (!e->hevc)
         frame_bad = intra + inter != blocks;
      if (!e->hevc && (e->skip_of[i] != 0u || e->me_x_of[i] != 0u || e->me_y_of[i] != 0u))
         frame_bad = 1;
      if (frame_bad && bad++ == 0u)
         snprintf(first, sizeof(first),
                  "frame=%u intra=%llu inter=%llu skip=%llu me_x=%llu me_y=%llu want blocks=%llu (IDR: inter=0, "
                  "H.264 intra=blocks, HEVC intra>0; P: H.264 intra+inter=blocks)",
                  i, (unsigned long long)intra, (unsigned long long)inter, (unsigned long long)e->skip_of[i],
                  (unsigned long long)e->me_x_of[i], (unsigned long long)e->me_y_of[i], (unsigned long long)blocks);
   }
   d12v_own(c, bad == 0u, "coding unit counts differ in %u frame(s): first %s", bad, first);
}

static void
d12v_venc_item(D12V_CTX *c, const D12V_VENC_ITEM *it, const D12V_VENC_EXTRA *x)
{
   D12V_ENC *e;
   D12V_H264_PLAN plan[D12V_VENC_MAX_FRAMES];
   UINT64 total = 0;

   if (!d12v_venc_start(c, it))
      return;
   /* QP 图的平均 QP、字节数与统计计数都是本驱动的取值：别家显卡上没有判据，直接 SKIP */
   if (!c->own && (x->qpmap != 0 || x->stats != 0)) {
      d12v_skip(c, "reason=driver_specific_value codec=%s AverageQP and the coding unit counts are values of this driver",
                it->codec == D3D12_VIDEO_ENCODER_CODEC_HEVC ? "HEVC" : "H264");
      return;
   }
   e = (D12V_ENC *)calloc(1, sizeof(*e));
   if (e == NULL) {
      d12v_fail(c, "step=host_memory (%zu bytes)", sizeof(*e));
      return;
   }
   e->c = c;
   e->it = it;
   e->x = *x;
   e->hevc = it->codec == D3D12_VIDEO_ENCODER_CODEC_HEVC;
   d12v_venc_describe(e);
   d12v_pure_h264_plan(it->frames, it->nonref, it->log2_fn_m4, plan);
   if (!d12v_venc_config(e) || !d12v_venc_support(e) || !d12v_venc_headers(e))
      goto out;
   if (x->qpmap == 1)
      e->qpmap_plain_bytes = d12v_venc_plain_first(c, it, x);
   if (!d12v_venc_open(e)) {
      d12v_line(c, "open step=%s hr=0x%08lx", e->step, (unsigned long)e->hr);
      d12v_reject(c, e->step, e->hr);
      goto out;
   }
   for (unsigned i = 0; i < it->frames; i++) {
      int ok;

      if (e->hevc)
         ok = d12v_venc_frame(e, i, 1, i == 0u ? -1 : (int)i - 1, 0u, i);
      else
         ok = d12v_venc_frame(e, i, plan[i].ref, plan[i].ref_frame, plan[i].frame_num, plan[i].poc);
      if (!ok) {
         d12v_line(c, "encode frame=%u step=%s hr=0x%08lx", i, e->step, (unsigned long)e->hr);
         d12v_reject(c, e->step, e->hr);
         goto out;
      }
      total += e->frame_bytes[i];
   }
   d12v_line(c, "encoded frames=%u stream_bytes=%zu metadata_mismatch=%u", it->frames, e->stream_bytes, e->md_bad);
   if (e->md_bad != 0u)
      d12v_fail(c, "encoder metadata differs in %u frame(s), first %s", e->md_bad, e->md_first);
   if (x->qpmap != 0)
      d12v_venc_judge_qpmap(c, e);
   if (x->stats)
      d12v_venc_judge_stats(c, e);
   if (it->cbr) {
      double actual = 0.0, err = 0.0;
      const int in = d12v_pure_cbr_window(total, it->frames, D12V_VENC_FPS, 1u, D12V_VENC_BITRATE, &actual, &err);

      d12v_line(c, "bitrate total_bytes=%llu frames=%u seconds=%.3f actual=%.0f target=%u error=%+.2f%% window=10%% %s%s",
                (unsigned long long)total, it->frames, (double)it->frames / D12V_VENC_FPS, actual, D12V_VENC_BITRATE, err,
                in ? "in" : "out", c->own ? "" : " (judged only on this driver)");
      if (c->own && !in)
         d12v_fail(c, "bitrate %.0f differs from %u by %+.2f%% (window 10%%)", actual, D12V_VENC_BITRATE, err);
   }
   if (x->ltr != 0) {
      d12v_line(c, "ltr_slice frames=%u mismatch=%u", it->frames, e->ltr_bad);
      if (e->ltr_bad != 0u)
         d12v_fail(c, "ltr slice header differs in %u frame(s), first %s", e->ltr_bad, e->ltr_first);
      d12v_line(c, "ltr_decode skipped (d12v_h264_walk does not track LTR/MMCO)");
   } else {
      d12v_venc_decode(e, e->hevc ? NULL : plan);
   }
out:
   d12v_venc_close(e);
   free(e);
}

/* 十一项的配置（与 d12v_venc_extra 逐项对应） */
static const D12V_VENC_ITEM d12v_venc_items[11] = {
   { "venc_h264_cqp", D3D12_VIDEO_ENCODER_CODEC_H264, D3D12_VIDEO_ENCODER_PROFILE_H264_HIGH, 1280u, 720u, 60u,
     VPC_PATTERN_A, 0,
     D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_H264_FLAG_ENABLE_CABAC_ENCODING |
         D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_H264_FLAG_USE_ADAPTIVE_8x8_TRANSFORM,
     2u, 4u, 5u, 0u, -1, D12V_EXP_H264E },
   { "venc_h264_cbr", D3D12_VIDEO_ENCODER_CODEC_H264, D3D12_VIDEO_ENCODER_PROFILE_H264_MAIN, 1920u, 1080u, 60u,
     VPC_PATTERN_B, 1, D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_H264_FLAG_USE_CONSTRAINED_INTRAPREDICTION, 0u, 0u, 2u, 1u,
     -1, D12V_EXP_H264E },
   { "venc_hevc_cqp", D3D12_VIDEO_ENCODER_CODEC_HEVC, D3D12_VIDEO_ENCODER_PROFILE_HEVC_MAIN, 1280u, 720u, 60u,
     VPC_PATTERN_A, 0, D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_FLAG_ENABLE_SAO_FILTER, 0u, 0u, 4u, 0u, -1,
     D12V_EXP_HEVCE },
   { "venc_hevc_cbr", D3D12_VIDEO_ENCODER_CODEC_HEVC, D3D12_VIDEO_ENCODER_PROFILE_HEVC_MAIN, 1920u, 1080u, 60u,
     VPC_PATTERN_B, 1, D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_FLAG_DISABLE_LOOP_FILTER_ACROSS_SLICES, 0u, 0u, 4u, 0u,
     -1, D12V_EXP_HEVCE },
   { "venc_nonref", D3D12_VIDEO_ENCODER_CODEC_H264, D3D12_VIDEO_ENCODER_PROFILE_H264_HIGH, 352u, 288u, 10u,
     VPC_PATTERN_A, 0,
     D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_H264_FLAG_ENABLE_CABAC_ENCODING |
         D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_H264_FLAG_USE_ADAPTIVE_8x8_TRANSFORM,
     2u, 4u, 5u, 0u, 5, D12V_EXP_H264E },
   { "venc_h264_qpmap", D3D12_VIDEO_ENCODER_CODEC_H264, D3D12_VIDEO_ENCODER_PROFILE_H264_HIGH, 1920u, 1080u, 10u,
     VPC_PATTERN_A, 0,
     D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_H264_FLAG_ENABLE_CABAC_ENCODING |
         D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_H264_FLAG_USE_ADAPTIVE_8x8_TRANSFORM,
     2u, 4u, 5u, 0u, -1, D12V_EXP_H264E },
   { "venc_hevc_qpmap", D3D12_VIDEO_ENCODER_CODEC_HEVC, D3D12_VIDEO_ENCODER_PROFILE_HEVC_MAIN, 1920u, 1080u, 10u,
     VPC_PATTERN_A, 0, D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_FLAG_ENABLE_SAO_FILTER, 0u, 0u, 4u, 0u, -1,
     D12V_EXP_HEVCE },
   { "venc_h264_absmap", D3D12_VIDEO_ENCODER_CODEC_H264, D3D12_VIDEO_ENCODER_PROFILE_H264_HIGH, 1280u, 720u, 10u,
     VPC_PATTERN_A, 0,
     D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_H264_FLAG_ENABLE_CABAC_ENCODING |
         D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_H264_FLAG_USE_ADAPTIVE_8x8_TRANSFORM,
     2u, 4u, 5u, 0u, -1, D12V_EXP_H264E },
   { "venc_stats_h264", D3D12_VIDEO_ENCODER_CODEC_H264, D3D12_VIDEO_ENCODER_PROFILE_H264_HIGH, 1920u, 1080u, 10u,
     VPC_PATTERN_A, 0,
     D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_H264_FLAG_ENABLE_CABAC_ENCODING |
         D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_H264_FLAG_USE_ADAPTIVE_8x8_TRANSFORM,
     2u, 4u, 5u, 0u, -1, D12V_EXP_H264E },
   { "venc_stats_hevc", D3D12_VIDEO_ENCODER_CODEC_HEVC, D3D12_VIDEO_ENCODER_PROFILE_HEVC_MAIN, 1920u, 1080u, 10u,
     VPC_PATTERN_A, 0, D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_FLAG_ENABLE_SAO_FILTER, 0u, 0u, 4u, 0u, -1,
     D12V_EXP_HEVCE },
   { "venc_h264_ltr", D3D12_VIDEO_ENCODER_CODEC_H264, D3D12_VIDEO_ENCODER_PROFILE_H264_HIGH, 1280u, 720u, 30u,
     VPC_PATTERN_A, 0,
     D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_H264_FLAG_ENABLE_CABAC_ENCODING |
         D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_H264_FLAG_USE_ADAPTIVE_8x8_TRANSFORM,
     2u, 4u, 5u, 0u, -1, D12V_EXP_H264E },
};

/* 十一项的扩展配置：常数 QP、QP 图、统计与 LTR（与 d12v_venc_items 逐项对应） */
static const D12V_VENC_EXTRA d12v_venc_extra[11] = {
   { D12V_VENC_QP, 0, 0, 0, 0, 0 }, /* venc_h264_cqp */
   { D12V_VENC_QP, 0, 0, 0, 0, 0 }, /* venc_h264_cbr */
   { D12V_VENC_QP, 0, 0, 0, 0, 0 }, /* venc_hevc_cqp */
   { D12V_VENC_QP, 0, 0, 0, 0, 0 }, /* venc_hevc_cbr */
   { D12V_VENC_QP, 0, 0, 0, 0, 0 }, /* venc_nonref */
   { 30u, 1, 10, 0, 35u, 0 },       /* venc_h264_qpmap */
   { 30u, 1, 10, 0, 35u, 0 },       /* venc_hevc_qpmap */
   { 0u, 2, 34, 0, 34u, 0 },        /* venc_h264_absmap：绝对图不用常数 QP */
   { D12V_VENC_QP, 0, 0, 1, 0, 0 }, /* venc_stats_h264 */
   { D12V_VENC_QP, 0, 0, 1, 0, 0 }, /* venc_stats_hevc */
   { D12V_VENC_QP, 0, 0, 0, 0, 1 }, /* venc_h264_ltr */
};

static void
d12v_venc_h264_cqp(D12V_CTX *c)
{
   d12v_venc_item(c, &d12v_venc_items[0], &d12v_venc_extra[0]);
}

static void
d12v_venc_h264_cbr(D12V_CTX *c)
{
   d12v_venc_item(c, &d12v_venc_items[1], &d12v_venc_extra[1]);
}

static void
d12v_venc_hevc_cqp(D12V_CTX *c)
{
   d12v_venc_item(c, &d12v_venc_items[2], &d12v_venc_extra[2]);
}

static void
d12v_venc_hevc_cbr(D12V_CTX *c)
{
   d12v_venc_item(c, &d12v_venc_items[3], &d12v_venc_extra[3]);
}

static void
d12v_venc_nonref(D12V_CTX *c)
{
   d12v_venc_item(c, &d12v_venc_items[4], &d12v_venc_extra[4]);
}

static void
d12v_venc_h264_qpmap(D12V_CTX *c)
{
   d12v_venc_item(c, &d12v_venc_items[5], &d12v_venc_extra[5]);
}

static void
d12v_venc_hevc_qpmap(D12V_CTX *c)
{
   d12v_venc_item(c, &d12v_venc_items[6], &d12v_venc_extra[6]);
}

static void
d12v_venc_h264_absmap(D12V_CTX *c)
{
   d12v_venc_item(c, &d12v_venc_items[7], &d12v_venc_extra[7]);
}

static void
d12v_venc_stats_h264(D12V_CTX *c)
{
   d12v_venc_item(c, &d12v_venc_items[8], &d12v_venc_extra[8]);
}

static void
d12v_venc_stats_hevc(D12V_CTX *c)
{
   d12v_venc_item(c, &d12v_venc_items[9], &d12v_venc_extra[9]);
}

static void
d12v_venc_h264_ltr(D12V_CTX *c)
{
   d12v_venc_item(c, &d12v_venc_items[10], &d12v_venc_extra[10]);
}

static const D12V_SUBTEST d12v_venc_tests[] = {
   { "venc_h264_cqp", d12v_venc_h264_cqp },
   { "venc_h264_cbr", d12v_venc_h264_cbr },
   { "venc_hevc_cqp", d12v_venc_hevc_cqp },
   { "venc_hevc_cbr", d12v_venc_hevc_cbr },
   { "venc_nonref", d12v_venc_nonref },
   { "venc_h264_qpmap", d12v_venc_h264_qpmap },
   { "venc_hevc_qpmap", d12v_venc_hevc_qpmap },
   { "venc_h264_absmap", d12v_venc_h264_absmap },
   { "venc_stats_h264", d12v_venc_stats_h264 },
   { "venc_stats_hevc", d12v_venc_stats_hevc },
   { "venc_h264_ltr", d12v_venc_h264_ltr },
};

static const D12V_GROUP d12v_venc_group = {
   "-venc",
   d12v_venc_tests,
   (unsigned)(sizeof(d12v_venc_tests) / sizeof(d12v_venc_tests[0])),
};

/* -only 按下标取 -venc 的子测试名（与光追三组的 d12p_*_name_at 同一接口） */
static const char *
d12v_venc_name_at(unsigned i)
{
   return d12v_venc_tests[i].name;
}

#endif /* D3D12PROBE_VENC_H */

