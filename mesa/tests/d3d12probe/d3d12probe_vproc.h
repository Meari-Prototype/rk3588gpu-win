/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_vproc.h —— -vproc：D3D12 视频处理（模块文档 docs\video\testing\d3d12probe-video\）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：VID-TEST-D12V
 *
 * 本文件是 d3d12probe.c 的一部分，在 d3d12probe_video.h 之后被包含，不单独编译。全部离屏：
 * 处理器的输出读回比对，不建窗口，不在屏幕上绘制。
 *
 * 十六项与解码探针 -d3d11vp、-d3d11e2e 的对应（前十四项的配置、图样与判据照那一项，期望用同一组纯函数，
 * 见 d3d12probe_vpure.h 的 d12v_pure_vp_*；后两项按自定义去隔行与参考帧重做自适应去隔行）：
 *   vproc_nv12_bgra_601、_709、vproc_full_range   vp_nv12_bgra_601、_709、vp_full_range
 *   vproc_scale                                   vp_scale_down 与 vp_scale_up
 *   vproc_rotate_mirror                           vp_rotate（90°、180°、270°）与 vp_mirror（水平、垂直）
 *   vproc_rect_bg                                 vp_src_dst_rect 与 vp_background
 *   vproc_p010_in、_yuy2_in、_ayuv_in、_rgb_in    vp_p010_in、vp_yuy2_in、vp_ayuv_in、vp_rgb_in
 *   vproc_nv12_out                                vp_nv12_out
 *   vproc_alpha_blend                             vp_multi_stream 与 vp_alpha 的平面 alpha 0.5
 *   vproc_bob                                     vp_deint_bob（本驱动的取值）
 *   vproc_procamp                                 vp_procamp 的亮度与对比度（本驱动的取值）
 *   vproc_deint_custom                            vp_deint_adaptive（静止条纹相对 bob 的误差不超一半）
 *   vproc_deint_custom_order                      vp_deint_adaptive_order（移动亮块两场质心位置）
 * 前十四项输入是 8×8 平坦块组成的图样（黑、白、灰与六种饱和色），参照在 CPU 上按同一颜色矩阵算，
 * 逐通道误差不超过 2，只比每块在输出里的中心像素；旋转与镜像对图样做坐标逆变换后核块色。
 *
 * 一个配置的步骤（写法照 mesa-26.0.8\src\gallium\drivers\d3d12\d3d12_video_proc.cpp 的
 * d3d12_video_processor_check_caps_and_create_processor 与 d3d12_video_processor_end_frame）：
 *   1. CheckFeatureSupport(VIDEO_PROCESS_SUPPORT)：输入的尺寸、格式与颜色空间、场类型、帧率 30/1，
 *      输出的格式与颜色空间；须置 SUPPORTED，并报出这个配置用到的能力位（旋转、镜像、alpha 混合、
 *      alpha 填充、亮度与对比度滤镜、bob 或自定义去隔行），输出尺寸须在 ScaleSupport.OutputSizeRange 之内。
 *   2. CheckFeatureSupport(VIDEO_PROCESS_REFERENCE_INFO) 取过去帧与将来帧的个数（前十四项都应为 0；
 *      两项自定义去隔行按答复给过去帧与将来帧）。
 *   3. CreateVideoProcessor：每路一份 D3D12_VIDEO_PROCESS_INPUT_STREAM_DESC（源与目标尺寸范围取
 *      OutputSizeRange，照 mesa；这一路的矩形比它的下限小时下限改取矩形的尺寸；两项自定义去隔行的上下限
 *      都只写这一帧的尺寸，原因见 d12v_vp_custom_create_vp），输出的格式、颜色空间、
 *      alpha 填充与背景色在建处理器时定下。
 *   4. 输入纹理（默认堆）按紧凑排列上传图样；输出纹理带 ALLOW_RENDER_TARGET（与解码探针 D3D11 的
 *      BIND_RENDER_TARGET 对应）。
 *   5. 视频处理列表：输出 COMMON → VIDEO_PROCESS_WRITE、当前与去重后的参考输入 COMMON → VIDEO_PROCESS_READ，
 *      ProcessFrames1（每路的源矩形、目标矩形、方向、平面 alpha、滤镜级别、场类型与 OutputIndex 在
 *      每帧的输入参数里给，自定义去隔行另带 ReferenceSet），再转回 COMMON；关列表、执行、等栅栏。
 *   6. 输出经复制队列读回，逐块中心与参照比（自定义去隔行比亮度差或亮块质心）。
 *
 * 判定（两层见 d3d12probe_video.h 文件头）：
 *   - 视频处理区域不支持、前十四项 PROCESS_SUPPORT 不报所需的格式或能力位、建对象或某一步被拒：d12v_reject
 *     （本驱动 FAIL、别家显卡 SKIP，写哪一步与 hr，明细行写配置名与读数）。
 *   - 自定义去隔行两项在 PROCESS_SUPPORT 不报 CUSTOM（或对照缺 BOB）时两层都判 SKIP。
 *   - 画出来但超差：前十二项两层都判 FAIL，写超差的块数与第一处读数；vproc_bob、vproc_procamp、
 *     vproc_deint_custom 与 vproc_deint_custom_order 按本驱动的取值判（d12v_own：本驱动 FAIL，
 *     别家显卡 INFO 与 SKIP reason=driver_specific_value）。这四项的期望或参考帧行为按本驱动定义，
 *     电脑的显卡定义不同。
 *   - 一项有几个配置时合成一行 TEST：有一个配置超差按上一条判；否则有一个没有画成，按第一个没有画成
 *     的原因判；全部相符判 PASS。
 */
#ifndef D3D12PROBE_VPROC_H
#define D3D12PROBE_VPROC_H

#define D12V_VP_MAX_SHOW 3u /* 每个配置写出的超差读数行数 */

/* 一个配置用的两条队列：视频处理队列与复制队列（上传与读回）。上传用复制队列的原因：输入纹理不带
 * SIMULTANEOUS_ACCESS，在直接队列上隐式提升到 COPY_DEST 这一写状态后，执行完不衰减回 COMMON；在复制
 * 队列上访问过的资源执行完一律衰减回 COMMON，视频处理列表上的 COMMON → VIDEO_PROCESS_READ 转换才成立
 * （D3D12 的隐式状态提升与衰减规则）。 */
typedef struct D12V_VP_ENV {
   D12V_CTX *c;
   D12V_QUEUE pq;
   D12V_QUEUE cq;
} D12V_VP_ENV;

/* 一个配置的处理器、纹理与结果 */
typedef struct D12V_VP_RIG {
   ID3D12VideoProcessor *vp;
   D12V_TEX in[D12V_VP_STREAMS];
   D12V_TEX out;
   D3D12_FEATURE_DATA_VIDEO_PROCESS_SUPPORT sup;
   float bright, contrast; /* 两个滤镜的实际系数（级别 × Multiplier）；没有启用时是 0 与 1 */
   const char *step;       /* 没有画成的一步；画成时为 NULL */
   HRESULT hr;             /* 那一步的返回值（没有返回值的检查为 S_OK） */
   char what[240];         /* 那一步的读数 */
} D12V_VP_RIG;

/* 记下没有画成的一步。返回 0，供 "return d12v_vp_stop(...)" 一类写法。 */
#if defined(__clang__) || defined(__GNUC__)
__attribute__((format(__printf__, 4, 5)))
#endif
static int
d12v_vp_stop(D12V_VP_RIG *r, const char *step, HRESULT hr, const char *fmt, ...)
{
   va_list ap;

   r->step = step;
   r->hr = hr;
   va_start(ap, fmt);
   vsnprintf(r->what, sizeof(r->what), fmt, ap);
   va_end(ap);
   return 0;
}

static const char *
d12v_vp_fmt(DXGI_FORMAT f)
{
   const char *n = d12v_pure_format_name(f);

   return n != NULL ? n : "?";
}

/* 颜色空间：YCbCr 按矩阵与范围取 2.0 版的 G22 LEFT 一档；RGB 取全范围 G22 P709 */
static DXGI_COLOR_SPACE_TYPE
d12v_vp_color_space(int yuv, int matrix, int full)
{
   if (!yuv)
      return DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
   if (matrix == VPR_M709)
      return full ? DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P709 : DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709;
   return full ? DXGI_COLOR_SPACE_YCBCR_FULL_G22_LEFT_P601 : DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P601;
}

/* 输出颜色空间：NV12 输出固定取 BT.601 有限范围，RGB 输出取全范围 */
static DXGI_COLOR_SPACE_TYPE
d12v_vp_out_color_space(const D12V_VP_CFG *cfg)
{
   return d12v_vp_color_space(cfg->out_fmt == DXGI_FORMAT_NV12, VPR_M601, VPR_LIMITED);
}

/* 配置的旋转与镜像对应的 D3D12 方向（本组不同时用旋转与镜像） */
static D3D12_VIDEO_PROCESS_ORIENTATION
d12v_vp_orientation(const D12V_VP_CFG *cfg)
{
   if (cfg->rot == 1u)
      return D3D12_VIDEO_PROCESS_ORIENTATION_CLOCKWISE_90;
   if (cfg->rot == 2u)
      return D3D12_VIDEO_PROCESS_ORIENTATION_CLOCKWISE_180;
   if (cfg->rot == 3u)
      return D3D12_VIDEO_PROCESS_ORIENTATION_CLOCKWISE_270;
   if (cfg->flip_h)
      return D3D12_VIDEO_PROCESS_ORIENTATION_FLIP_HORIZONTAL;
   if (cfg->flip_v)
      return D3D12_VIDEO_PROCESS_ORIENTATION_FLIP_VERTICAL;
   return D3D12_VIDEO_PROCESS_ORIENTATION_DEFAULT;
}

/* 这个配置要求 PROCESS_SUPPORT 报出的能力位 */
static D3D12_VIDEO_PROCESS_FEATURE_FLAGS
d12v_vp_features(const D12V_VP_CFG *cfg)
{
   UINT f = D3D12_VIDEO_PROCESS_FEATURE_FLAG_NONE;

   if (cfg->rot != 0u)
      f |= D3D12_VIDEO_PROCESS_FEATURE_FLAG_ROTATION;
   if (cfg->flip_h || cfg->flip_v)
      f |= D3D12_VIDEO_PROCESS_FEATURE_FLAG_FLIP;
   if (cfg->use_alpha)
      f |= D3D12_VIDEO_PROCESS_FEATURE_FLAG_ALPHA_BLENDING;
   if (cfg->use_bg)
      f |= D3D12_VIDEO_PROCESS_FEATURE_FLAG_ALPHA_FILL;
   return (D3D12_VIDEO_PROCESS_FEATURE_FLAGS)f;
}

static D3D12_VIDEO_PROCESS_FILTER_FLAGS
d12v_vp_filters(const D12V_VP_CFG *cfg)
{
   UINT f = D3D12_VIDEO_PROCESS_FILTER_FLAG_NONE;

   if (cfg->use_bright)
      f |= D3D12_VIDEO_PROCESS_FILTER_FLAG_BRIGHTNESS;
   if (cfg->use_contrast)
      f |= D3D12_VIDEO_PROCESS_FILTER_FLAG_CONTRAST;
   return (D3D12_VIDEO_PROCESS_FILTER_FLAGS)f;
}

/* 一个滤镜的范围检查，并把级别换成实际系数（VppFilterLevel） */
static int
d12v_vp_filter_level(D12V_CTX *c, const D12V_VP_CFG *cfg, D12V_VP_RIG *r, D3D12_VIDEO_PROCESS_FILTER filter,
                     const char *label, int level, float *actual)
{
   const D3D12_VIDEO_PROCESS_FILTER_RANGE *rg = &r->sup.FilterRangeSupport[filter];

   *actual = (float)level * rg->Multiplier;
   d12v_line(c, "config=%s filter=%s range min=%d max=%d default=%d multiplier=%f level=%d actual=%f", cfg->name, label,
             rg->Minimum, rg->Maximum, rg->Default, (double)rg->Multiplier, level, (double)*actual);
   if (level < rg->Minimum || level > rg->Maximum)
      return d12v_vp_stop(r, "filter_range", S_OK, "%s level %d is outside the reported range %d..%d", label, level,
                          rg->Minimum, rg->Maximum);
   return 1;
}

static void
d12v_vp_rig_close(D12V_VP_RIG *r)
{
   for (unsigned s = 0; s < D12V_VP_STREAMS; s++)
      d12v_tex_release(&r->in[s]);
   d12v_tex_release(&r->out);
   if (r->vp != NULL)
      r->vp->lpVtbl->Release(r->vp);
   r->vp = NULL;
}

/* 建一个配置的处理器、输入（已上传图样）与输出纹理。bob 为 1 时输入是顶场优先的隔行帧（图样取
 * d12v_pure_vp_bob_fill），处理器按 bob 去隔行建。返回 1 = 建成；0 = r->step/hr/what 是原因。 */
static int
d12v_vp_rig_open(D12V_VP_ENV *e, const D12V_VP_CFG *cfg, int bob, D12V_VP_RIG *r)
{
   D12V_CTX *c = e->c;
   const D3D12_VIDEO_FIELD_TYPE field = bob ? D3D12_VIDEO_FIELD_TYPE_INTERLACED_TOP_FIELD_FIRST : D3D12_VIDEO_FIELD_TYPE_NONE;
   const DXGI_RATIONAL rate = { 30u, 1u };
   const DXGI_COLOR_SPACE_TYPE in_cs = d12v_vp_color_space(d12v_pure_vp_is_yuv(cfg->in_fmt), cfg->matrix, cfg->full);
   const DXGI_COLOR_SPACE_TYPE out_cs = d12v_vp_out_color_space(cfg);
   const UINT need_feat = (UINT)d12v_vp_features(cfg);
   const UINT need_filt = (UINT)d12v_vp_filters(cfg);
   D3D12_FEATURE_DATA_VIDEO_PROCESS_REFERENCE_INFO ri;
   D3D12_VIDEO_PROCESS_INPUT_STREAM_DESC idesc[D12V_VP_STREAMS];
   D3D12_VIDEO_PROCESS_OUTPUT_STREAM_DESC odesc;
   const D3D12_VIDEO_SIZE_RANGE *range;
   D12V_LAYOUT lay;
   HRESULT hr;

   memset(r, 0, sizeof(*r));
   r->bright = 0.0f;
   r->contrast = 1.0f;

   /* 1. 能力 */
   r->sup.NodeIndex = 0;
   r->sup.InputSample.Width = cfg->iw;
   r->sup.InputSample.Height = cfg->ih;
   r->sup.InputSample.Format.Format = cfg->in_fmt;
   r->sup.InputSample.Format.ColorSpace = in_cs;
   r->sup.InputFieldType = field;
   r->sup.InputStereoFormat = D3D12_VIDEO_FRAME_STEREO_FORMAT_NONE;
   r->sup.InputFrameRate = rate;
   r->sup.OutputFormat.Format = cfg->out_fmt;
   r->sup.OutputFormat.ColorSpace = out_cs;
   r->sup.OutputStereoFormat = D3D12_VIDEO_FRAME_STEREO_FORMAT_NONE;
   r->sup.OutputFrameRate = rate;
   hr = c->vdev->lpVtbl->CheckFeatureSupport(c->vdev, D3D12_FEATURE_VIDEO_PROCESS_SUPPORT, &r->sup, (UINT)sizeof(r->sup));
   range = &r->sup.ScaleSupport.OutputSizeRange;
   d12v_line(c,
             "config=%s in=%s cs_in=%u out=%s cs_out=%u size=%ux%u->%ux%u field=%u support_hr=0x%08lx flags=0x%x "
             "feature=0x%x need=0x%x deinterlace=0x%x filter=0x%x need_filter=0x%x out_range=%ux%u..%ux%u",
             cfg->name, d12v_vp_fmt(cfg->in_fmt), (unsigned)in_cs, d12v_vp_fmt(cfg->out_fmt), (unsigned)out_cs, cfg->iw,
             cfg->ih, cfg->ow, cfg->oh, (unsigned)field, (unsigned long)hr, (unsigned)r->sup.SupportFlags,
             (unsigned)r->sup.FeatureSupport, need_feat, (unsigned)r->sup.DeinterlaceSupport,
             (unsigned)r->sup.FilterSupport, need_filt, range->MinWidth, range->MinHeight, range->MaxWidth,
             range->MaxHeight);
   if (FAILED(hr))
      return d12v_vp_stop(r, "process_support", hr, "CheckFeatureSupport(VIDEO_PROCESS_SUPPORT) failed");
   if ((r->sup.SupportFlags & D3D12_VIDEO_PROCESS_SUPPORT_FLAG_SUPPORTED) == 0)
      return d12v_vp_stop(r, "process_support", S_OK, "SupportFlags=0x%x without SUPPORTED for %s -> %s",
                          (unsigned)r->sup.SupportFlags, d12v_vp_fmt(cfg->in_fmt), d12v_vp_fmt(cfg->out_fmt));
   if (((UINT)r->sup.FeatureSupport & need_feat) != need_feat)
      return d12v_vp_stop(r, "process_feature", S_OK, "FeatureSupport=0x%x lacks 0x%x", (unsigned)r->sup.FeatureSupport,
                          need_feat & ~(UINT)r->sup.FeatureSupport);
   if (((UINT)r->sup.FilterSupport & need_filt) != need_filt)
      return d12v_vp_stop(r, "process_filter", S_OK, "FilterSupport=0x%x lacks 0x%x", (unsigned)r->sup.FilterSupport,
                          need_filt & ~(UINT)r->sup.FilterSupport);
   if (bob && (r->sup.DeinterlaceSupport & D3D12_VIDEO_PROCESS_DEINTERLACE_FLAG_BOB) == 0)
      return d12v_vp_stop(r, "process_deinterlace", S_OK, "DeinterlaceSupport=0x%x lacks BOB",
                          (unsigned)r->sup.DeinterlaceSupport);
   if (cfg->ow < range->MinWidth || cfg->ow > range->MaxWidth || cfg->oh < range->MinHeight ||
       cfg->oh > range->MaxHeight)
      return d12v_vp_stop(r, "process_scale", S_OK, "output %ux%u outside OutputSizeRange %ux%u..%ux%u", cfg->ow,
                          cfg->oh, range->MinWidth, range->MinHeight, range->MaxWidth, range->MaxHeight);
   if (cfg->use_bright &&
       !d12v_vp_filter_level(c, cfg, r, D3D12_VIDEO_PROCESS_FILTER_BRIGHTNESS, "brightness", cfg->bright_level,
                             &r->bright))
      return 0;
   if (cfg->use_contrast &&
       !d12v_vp_filter_level(c, cfg, r, D3D12_VIDEO_PROCESS_FILTER_CONTRAST, "contrast", cfg->contrast_level,
                             &r->contrast))
      return 0;
   if (cfg->streams > 1u) {
      D3D12_FEATURE_DATA_VIDEO_PROCESS_MAX_INPUT_STREAMS mis;

      memset(&mis, 0, sizeof(mis));
      hr = c->vdev->lpVtbl->CheckFeatureSupport(c->vdev, D3D12_FEATURE_VIDEO_PROCESS_MAX_INPUT_STREAMS, &mis,
                                                (UINT)sizeof(mis));
      d12v_line(c, "config=%s max_input_streams hr=0x%08lx count=%u need=%u", cfg->name, (unsigned long)hr,
                mis.MaxInputStreams, cfg->streams);
      if (FAILED(hr))
         return d12v_vp_stop(r, "max_input_streams", hr, "CheckFeatureSupport(VIDEO_PROCESS_MAX_INPUT_STREAMS) failed");
      if (mis.MaxInputStreams < cfg->streams)
         return d12v_vp_stop(r, "max_input_streams", S_OK, "MaxInputStreams=%u, this config needs %u",
                             mis.MaxInputStreams, cfg->streams);
   }

   /* 2. 过去帧与将来帧（照 mesa：按将要建的描述查） */
   memset(&ri, 0, sizeof(ri));
   ri.NodeIndex = 0;
   ri.DeinterlaceMode = bob ? D3D12_VIDEO_PROCESS_DEINTERLACE_FLAG_BOB : D3D12_VIDEO_PROCESS_DEINTERLACE_FLAG_NONE;
   ri.Filters = (D3D12_VIDEO_PROCESS_FILTER_FLAGS)need_filt;
   ri.FeatureSupport = (D3D12_VIDEO_PROCESS_FEATURE_FLAGS)need_feat;
   ri.InputFrameRate = rate;
   ri.OutputFrameRate = rate;
   ri.EnableAutoProcessing = FALSE;
   hr = c->vdev->lpVtbl->CheckFeatureSupport(c->vdev, D3D12_FEATURE_VIDEO_PROCESS_REFERENCE_INFO, &ri, (UINT)sizeof(ri));
   if (FAILED(hr))
      return d12v_vp_stop(r, "reference_info", hr, "CheckFeatureSupport(VIDEO_PROCESS_REFERENCE_INFO) failed");
   if (ri.PastFrames != 0u || ri.FutureFrames != 0u)
      return d12v_vp_stop(r, "reference_info", S_OK,
                          "PastFrames=%u FutureFrames=%u; this probe gives no reference frames", ri.PastFrames,
                          ri.FutureFrames);

   /* 3. 处理器 */
   memset(idesc, 0, sizeof(idesc));
   for (unsigned s = 0; s < cfg->streams; s++) {
      const D12V_VP_STREAM *st = &cfg->s[s];
      const UINT sw = st->use_src ? (UINT)(st->src.right - st->src.left) : cfg->iw;
      const UINT sh = st->use_src ? (UINT)(st->src.bottom - st->src.top) : cfg->ih;
      const UINT dw = st->use_dst ? (UINT)(st->dst.right - st->dst.left) : cfg->ow;
      const UINT dh = st->use_dst ? (UINT)(st->dst.bottom - st->dst.top) : cfg->oh;

      idesc[s].Format = cfg->in_fmt;
      idesc[s].ColorSpace = in_cs;
      idesc[s].SourceAspectRatio.Numerator = 1u;
      idesc[s].SourceAspectRatio.Denominator = 1u;
      idesc[s].DestinationAspectRatio = idesc[s].SourceAspectRatio;
      idesc[s].FrameRate = rate;
      /* 源矩形与目标矩形的尺寸范围：上限取 OutputSizeRange（照 mesa），下限取这一路实际用的矩形，
       * 运行时按它核每帧给的两个矩形 */
      idesc[s].SourceSizeRange = *range;
      idesc[s].SourceSizeRange.MinWidth = sw < range->MinWidth ? sw : range->MinWidth;
      idesc[s].SourceSizeRange.MinHeight = sh < range->MinHeight ? sh : range->MinHeight;
      idesc[s].DestinationSizeRange = *range;
      idesc[s].DestinationSizeRange.MinWidth = dw < range->MinWidth ? dw : range->MinWidth;
      idesc[s].DestinationSizeRange.MinHeight = dh < range->MinHeight ? dh : range->MinHeight;
      idesc[s].EnableOrientation = (cfg->rot != 0u || cfg->flip_h || cfg->flip_v) && s == 0u;
      idesc[s].FilterFlags = s == 0u ? (D3D12_VIDEO_PROCESS_FILTER_FLAGS)need_filt : D3D12_VIDEO_PROCESS_FILTER_FLAG_NONE;
      idesc[s].StereoFormat = D3D12_VIDEO_FRAME_STEREO_FORMAT_NONE;
      idesc[s].FieldType = field;
      idesc[s].DeinterlaceMode = bob ? D3D12_VIDEO_PROCESS_DEINTERLACE_FLAG_BOB : D3D12_VIDEO_PROCESS_DEINTERLACE_FLAG_NONE;
      idesc[s].EnableAlphaBlending = cfg->use_alpha && s == 0u;
      idesc[s].NumPastFrames = 0u;
      idesc[s].NumFutureFrames = 0u;
      idesc[s].EnableAutoProcessing = FALSE;
   }
   memset(&odesc, 0, sizeof(odesc));
   odesc.Format = cfg->out_fmt;
   odesc.ColorSpace = out_cs;
   /* 背景色按 RGBA 给（输出是 RGB）；配置要背景色时 alpha 取背景色的 A（1.0），否则不透明 */
   odesc.AlphaFillMode = cfg->use_bg ? D3D12_VIDEO_PROCESS_ALPHA_FILL_MODE_BACKGROUND : D3D12_VIDEO_PROCESS_ALPHA_FILL_MODE_OPAQUE;
   odesc.AlphaFillModeSourceStreamIndex = 0u;
   odesc.BackgroundColor[0] = cfg->use_bg ? (float)cfg->bg[0] / 255.0f : 0.0f;
   odesc.BackgroundColor[1] = cfg->use_bg ? (float)cfg->bg[1] / 255.0f : 0.0f;
   odesc.BackgroundColor[2] = cfg->use_bg ? (float)cfg->bg[2] / 255.0f : 0.0f;
   odesc.BackgroundColor[3] = 1.0f;
   odesc.FrameRate = rate;
   odesc.EnableStereo = FALSE;
   hr = c->vdev->lpVtbl->CreateVideoProcessor(c->vdev, 0u, &odesc, cfg->streams, idesc, &IID_ID3D12VideoProcessor,
                                              (void **)&r->vp);
   if (FAILED(hr) || r->vp == NULL)
      return d12v_vp_stop(r, "create_video_processor", hr, "%u stream(s) %s -> %s", cfg->streams,
                          d12v_vp_fmt(cfg->in_fmt), d12v_vp_fmt(cfg->out_fmt));

   /* 4. 纹理：每路一张输入，按紧凑排列上传图样 */
   for (unsigned s = 0; s < cfg->streams; s++) {
      const size_t bytes = d12v_pure_vp_bytes(cfg->in_fmt, cfg->iw, cfg->ih);
      uint8_t *buf;

      hr = d12v_tex_create(c->dev, cfg->in_fmt, cfg->iw, cfg->ih, 1, D3D12_RESOURCE_FLAG_NONE, &r->in[s]);
      if (FAILED(hr))
         return d12v_vp_stop(r, "create_input_texture", hr, "stream %u %ux%u %s", s, cfg->iw, cfg->ih,
                             d12v_vp_fmt(cfg->in_fmt));
      d12v_tex_layout(c->dev, &r->in[s], 0, &lay);
      if (lay.packed_bytes != (UINT64)bytes)
         return d12v_vp_stop(r, "input_layout", S_OK, "%s %ux%u packs to %llu bytes, the pattern has %zu",
                             d12v_vp_fmt(cfg->in_fmt), cfg->iw, cfg->ih, (unsigned long long)lay.packed_bytes, bytes);
      buf = (uint8_t *)calloc(1, bytes);
      if (buf == NULL)
         return d12v_vp_stop(r, "input_pattern", E_OUTOFMEMORY, "calloc(%zu)", bytes);
      if (bob)
         d12v_pure_vp_bob_fill(cfg->iw, cfg->ih, buf);
      else
         d12v_pure_vp_fill(cfg, cfg->s[s].shift, buf);
      hr = d12v_tex_upload(c->dev, &e->cq, &r->in[s], 0, buf);
      free(buf);
      if (FAILED(hr))
         return d12v_vp_stop(r, e->cq.step != NULL ? e->cq.step : "upload", hr, "stream %u", s);
   }
   hr = d12v_tex_create(c->dev, cfg->out_fmt, cfg->ow, cfg->oh, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, &r->out);
   if (FAILED(hr))
      return d12v_vp_stop(r, "create_output_texture", hr, "%ux%u %s with ALLOW_RENDER_TARGET", cfg->ow, cfg->oh,
                          d12v_vp_fmt(cfg->out_fmt));
   d12v_tex_layout(c->dev, &r->out, 0, &lay);
   if (lay.packed_bytes != (UINT64)d12v_pure_vp_bytes(cfg->out_fmt, cfg->ow, cfg->oh))
      return d12v_vp_stop(r, "output_layout", S_OK, "%s %ux%u packs to %llu bytes", d12v_vp_fmt(cfg->out_fmt), cfg->ow,
                          cfg->oh, (unsigned long long)lay.packed_bytes);
   return 1;
}

/* 一次 ProcessFrames1：录屏障、处理、屏障回 COMMON，执行并等完。output_index 是 bob 的第几场。 */
static int
d12v_vp_rig_process(D12V_VP_ENV *e, const D12V_VP_CFG *cfg, int bob, UINT output_index, D12V_VP_RIG *r)
{
   D12V_QUEUE *q = &e->pq;
   D3D12_RESOURCE_BARRIER bar[1 + D12V_VP_STREAMS];
   D3D12_VIDEO_PROCESS_INPUT_STREAM_ARGUMENTS1 in[D12V_VP_STREAMS];
   D3D12_VIDEO_PROCESS_OUTPUT_STREAM_ARGUMENTS out;
   const UINT nb = 1u + cfg->streams;
   HRESULT hr;

   memset(bar, 0, sizeof(bar));
   for (UINT i = 0; i < nb; i++) {
      bar[i].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
      bar[i].Transition.pResource = i == 0u ? r->out.res : r->in[i - 1u].res;
      bar[i].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
      bar[i].Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
      bar[i].Transition.StateAfter =
          i == 0u ? D3D12_RESOURCE_STATE_VIDEO_PROCESS_WRITE : D3D12_RESOURCE_STATE_VIDEO_PROCESS_READ;
   }
   memset(in, 0, sizeof(in));
   for (UINT s = 0; s < cfg->streams; s++) {
      const D12V_VP_STREAM *st = &cfg->s[s];
      D3D12_RECT src = { 0, 0, (LONG)cfg->iw, (LONG)cfg->ih };
      D3D12_RECT dst = { 0, 0, (LONG)cfg->ow, (LONG)cfg->oh };

      if (st->use_src)
         src = st->src;
      if (st->use_dst)
         dst = st->dst;
      in[s].InputStream[0].pTexture2D = r->in[s].res;
      in[s].InputStream[0].Subresource = 0u;
      in[s].Transform.SourceRectangle = src;
      in[s].Transform.DestinationRectangle = dst;
      in[s].Transform.Orientation = s == 0u ? d12v_vp_orientation(cfg) : D3D12_VIDEO_PROCESS_ORIENTATION_DEFAULT;
      in[s].Flags = D3D12_VIDEO_PROCESS_INPUT_STREAM_FLAG_NONE;
      in[s].RateInfo.OutputIndex = output_index;
      in[s].RateInfo.InputFrameOrField = 0u;
      if (s == 0u) {
         if (cfg->use_bright)
            in[s].FilterLevels[D3D12_VIDEO_PROCESS_FILTER_BRIGHTNESS] = cfg->bright_level;
         if (cfg->use_contrast)
            in[s].FilterLevels[D3D12_VIDEO_PROCESS_FILTER_CONTRAST] = cfg->contrast_level;
         in[s].AlphaBlending.Enable = cfg->use_alpha ? TRUE : FALSE;
         in[s].AlphaBlending.Alpha = cfg->use_alpha ? cfg->alpha : 1.0f;
      } else {
         in[s].AlphaBlending.Alpha = 1.0f;
      }
      in[s].FieldType = bob ? D3D12_VIDEO_FIELD_TYPE_INTERLACED_TOP_FIELD_FIRST : D3D12_VIDEO_FIELD_TYPE_NONE;
   }
   memset(&out, 0, sizeof(out));
   out.OutputStream[0].pTexture2D = r->out.res;
   out.OutputStream[0].Subresource = 0u;
   out.TargetRectangle.left = 0;
   out.TargetRectangle.top = 0;
   out.TargetRectangle.right = (LONG)cfg->ow;
   out.TargetRectangle.bottom = (LONG)cfg->oh;

   hr = d12v_queue_begin(q);
   if (FAILED(hr))
      return d12v_vp_stop(r, q->step, hr, "video process list");
   q->proc->lpVtbl->ResourceBarrier(q->proc, nb, bar);
   q->proc->lpVtbl->ProcessFrames1(q->proc, r->vp, &out, cfg->streams, in);
   for (UINT i = 0; i < nb; i++) {
      const D3D12_RESOURCE_STATES t = bar[i].Transition.StateBefore;

      bar[i].Transition.StateBefore = bar[i].Transition.StateAfter;
      bar[i].Transition.StateAfter = t;
   }
   q->proc->lpVtbl->ResourceBarrier(q->proc, nb, bar);
   hr = d12v_queue_finish(q);
   if (FAILED(hr))
      return d12v_vp_stop(r, q->step != NULL ? q->step : "process_frames", hr, "ProcessFrames1 output_index=%u",
                          output_index);
   return 1;
}

/* 读回输出（紧凑排列）。返回分配的缓冲（调用方 free），失败时 NULL 并记原因。 */
static uint8_t *
d12v_vp_rig_read(D12V_VP_ENV *e, const D12V_VP_CFG *cfg, D12V_VP_RIG *r)
{
   const size_t bytes = d12v_pure_vp_bytes(cfg->out_fmt, cfg->ow, cfg->oh);
   uint8_t *buf = (uint8_t *)malloc(bytes);
   HRESULT hr;

   if (buf == NULL) {
      (void)d12v_vp_stop(r, "readback", E_OUTOFMEMORY, "malloc(%zu)", bytes);
      return NULL;
   }
   hr = d12v_tex_readback(e->c->dev, &e->cq, &r->out, 0, buf);
   if (FAILED(hr)) {
      (void)d12v_vp_stop(r, e->cq.step != NULL ? e->cq.step : "readback", hr, "output %ux%u %s", cfg->ow, cfg->oh,
                         d12v_vp_fmt(cfg->out_fmt));
      free(buf);
      return NULL;
   }
   return buf;
}

/* 一个配置的结果 */
typedef struct D12V_VP_RESULT {
   int drawn;       /* 1 = 画成并比过 */
   unsigned checked; /* 比过的块中心数 */
   unsigned bad;     /* 超差的块中心数 */
   char first[160];  /* 第一处超差的读数 */
   const char *step; /* 没有画成的一步 */
   HRESULT hr;
   char what[240];
} D12V_VP_RESULT;

/* 跑一个配置：建、画一次、读回、逐个块中心比对（VppRun）。明细行写能力、结果与前几处超差。 */
static void
d12v_vp_run(D12V_VP_ENV *e, const D12V_VP_CFG *cfg, D12V_VP_RESULT *res)
{
   D12V_CTX *c = e->c;
   const int nv12_out = cfg->out_fmt == DXGI_FORMAT_NV12;
   D12V_VP_RIG r;
   uint8_t *buf = NULL;

   memset(res, 0, sizeof(*res));
   if (d12v_vp_rig_open(e, cfg, 0, &r) && d12v_vp_rig_process(e, cfg, 0, 0u, &r))
      buf = d12v_vp_rig_read(e, cfg, &r);
   if (buf != NULL) {
      for (UINT y = 0; y < cfg->oh; y++)
         for (UINT x = 0; x < cfg->ow; x++) {
            uint8_t want[3];
            uint32_t got[3], a;
            int miss_a;

            if (!d12v_pure_vp_expect(cfg, r.bright, r.contrast, x, y, want))
               continue;
            d12v_pure_vp_got(cfg->out_fmt, cfg->ow, cfg->oh, buf, x, y, got, &a);
            res->checked++;
            miss_a = cfg->check_alpha && d12v_pure_vp_beyond(a, cfg->want_alpha);
            if (!d12v_pure_vp_beyond(got[0], want[0]) && !d12v_pure_vp_beyond(got[1], want[1]) &&
                !d12v_pure_vp_beyond(got[2], want[2]) && !miss_a)
               continue;
            if (res->bad == 0u)
               snprintf(res->first, sizeof(res->first), "%s %u,%u want %u,%u,%u got %u,%u,%u alpha %u", nv12_out ? "yuv" : "px",
                        x, y, want[0], want[1], want[2], got[0], got[1], got[2], a);
            if (res->bad < D12V_VP_MAX_SHOW)
               d12v_line(c, "config=%s %s=%u,%u want=%u,%u,%u got=%u,%u,%u diff=%+d,%+d,%+d alpha=%u%s", cfg->name,
                         nv12_out ? "yuv" : "px", x, y, want[0], want[1], want[2], got[0], got[1], got[2],
                         (int)got[0] - (int)want[0], (int)got[1] - (int)want[1], (int)got[2] - (int)want[2], a,
                         miss_a ? " alpha_mismatch" : "");
            res->bad++;
         }
      free(buf);
      res->drawn = 1;
      d12v_line(c, "config=%s result=%s compared=%u beyond_tolerance=%u tolerance=%u", cfg->name,
                res->checked == 0u ? "no_block_center" : res->bad != 0u ? "differs" : "matches", res->checked, res->bad,
                (unsigned)VPP_TOL);
   } else {
      res->step = r.step;
      res->hr = r.hr;
      snprintf(res->what, sizeof(res->what), "%s", r.what);
      d12v_line(c, "config=%s result=not_drawn step=%s hr=0x%08lx %s", cfg->name, r.step != NULL ? r.step : "?",
                (unsigned long)r.hr, r.what);
   }
   d12v_vp_rig_close(&r);
}

/* 开一个配置的两条队列；失败时按 d12v_reject 记下并返回 0。视频处理区域不支持时同样记下。 */
static int
d12v_vp_env_open(D12V_CTX *c, D12V_VP_ENV *e)
{
   memset(e, 0, sizeof(*e));
   e->c = c;
   if (!c->area.VideoProcessSupport) {
      d12v_line(c, "skipped area_process=0 area_hr=0x%08lx", (unsigned long)c->area_hr);
      d12v_reject(c, "process_area", c->area_hr);
      return 0;
   }
   if (FAILED(d12v_queue_open(c->dev, D3D12_COMMAND_LIST_TYPE_VIDEO_PROCESS, &e->pq))) {
      d12v_line(c, "video_process queue step=%s hr=0x%08lx", e->pq.step, (unsigned long)e->pq.hr);
      d12v_reject(c, e->pq.step, e->pq.hr);
      return 0;
   }
   if (FAILED(d12v_queue_open(c->dev, D3D12_COMMAND_LIST_TYPE_COPY, &e->cq))) {
      d12v_line(c, "copy queue step=%s hr=0x%08lx", e->cq.step, (unsigned long)e->cq.hr);
      d12v_reject(c, e->cq.step, e->cq.hr);
      return 0;
   }
   return 1;
}

static void
d12v_vp_env_close(D12V_VP_ENV *e)
{
   d12v_queue_close(&e->pq);
   d12v_queue_close(&e->cq);
}

/* 一项的判定：n 个配置合成一行 TEST（VppJudge）。own 为 1 时超差按本驱动的取值判。
 * 视频处理区域不支持或第一个配置的队列建不成时 d12v_vp_env_open 已记下原因，这一项停在那里；
 * 后面某个配置的队列建不成时，这个配置记为没有画成，不再运行其后的配置，前面已比过的配置
 * 仍然判超差（超差的 FAIL 高于被拒的 SKIP）。某一步的栅栏等待超时后同样不再运行其后的配置。 */
static void
d12v_vp_judge(D12V_CTX *c, const D12V_VP_CFG *cfgs, unsigned n, int own)
{
   D12V_VP_ENV e;
   D12V_VP_RESULT res, first_stop, first_bad;
   const char *bad_name = NULL, *stop_name = NULL;

   memset(&first_stop, 0, sizeof(first_stop));
   memset(&first_bad, 0, sizeof(first_bad));
   for (unsigned i = 0; i < n && g_vrebuild == NULL; i++) {
      /* 每个配置用新的队列：一个配置的列表关闭失败后，那张列表与分配器不能再复位 */
      if (!d12v_vp_env_open(c, &e)) {
         const D12V_QUEUE *fq = e.pq.step != NULL ? &e.pq : &e.cq;

         d12v_vp_env_close(&e);
         if (i == 0u)
            return;
         if (stop_name == NULL) {
            stop_name = cfgs[i].name;
            memset(&first_stop, 0, sizeof(first_stop));
            first_stop.step = fq->step;
            first_stop.hr = fq->hr;
         }
         break;
      }
      d12v_vp_run(&e, &cfgs[i], &res);
      d12v_vp_env_close(&e);
      if (res.drawn && (res.bad != 0u || res.checked == 0u)) {
         if (bad_name == NULL) {
            bad_name = cfgs[i].name;
            first_bad = res;
         }
      } else if (!res.drawn && stop_name == NULL) {
         stop_name = cfgs[i].name;
         first_stop = res;
      }
   }
   if (bad_name != NULL) {
      if (first_bad.checked == 0u)
         d12v_fail(c, "config=%s step=compare no block center was compared (a defect of this config)", bad_name);
      else if (own)
         d12v_own(c, 0, "config=%s beyond_tolerance=%u/%u first %s", bad_name, first_bad.bad, first_bad.checked,
                  first_bad.first);
      else
         d12v_fail(c, "config=%s step=compare beyond_tolerance=%u/%u tolerance=%u first %s", bad_name, first_bad.bad,
                   first_bad.checked, (unsigned)VPP_TOL, first_bad.first);
   } else if (stop_name != NULL) {
      d12v_reject(c, first_stop.step != NULL ? first_stop.step : "?", first_stop.hr);
   }
}

/* ---- 十六项 ------------------------------------------------------------------- */

#define D12V_VP_NV12 DXGI_FORMAT_NV12
#define D12V_VP_BGRA DXGI_FORMAT_B8G8R8A8_UNORM

static void
d12v_vproc_one(D12V_CTX *c, const char *name, DXGI_FORMAT in, DXGI_FORMAT out, int matrix, int full)
{
   D12V_VP_CFG cfg;

   d12v_pure_vp_cfg(&cfg, name, in, out, 64u, 64u, 64u, 64u, matrix, full);
   d12v_vp_judge(c, &cfg, 1u, 0);
}

static void
d12v_vproc_nv12_bgra_601(D12V_CTX *c)
{
   d12v_vproc_one(c, "vproc_nv12_bgra_601", D12V_VP_NV12, D12V_VP_BGRA, VPR_M601, VPR_LIMITED);
}

static void
d12v_vproc_nv12_bgra_709(D12V_CTX *c)
{
   d12v_vproc_one(c, "vproc_nv12_bgra_709", D12V_VP_NV12, D12V_VP_BGRA, VPR_M709, VPR_LIMITED);
}

/* 全幅的一项矩阵取 709（与 vp_full_range 同） */
static void
d12v_vproc_full_range(D12V_CTX *c)
{
   d12v_vproc_one(c, "vproc_full_range", D12V_VP_NV12, D12V_VP_BGRA, VPR_M709, VPR_FULL);
}

/* 缩小到 3/4（128×128 → 96×96）与放大一倍（64×64 → 128×128）。缩小一项与解码探针的 vp_scale_down
 * （64×64 → 32×32）不同，原因有两条：
 *   - 输出尺寸须在 PROCESS_SUPPORT 报的 ScaleSupport.OutputSizeRange 之内，电脑 NVIDIA 显卡报的下限是
 *     64×64；在这块显卡上，建处理器时 DestinationSizeRange 的下限取 32×32 时 CreateVideoProcessor 回
 *     E_INVALIDARG（取 32×64 时建得成，vproc_alpha_blend 第二路的目标矩形就是 32×64）；
 *   - 缩小一半时块在输出里只长 4 像素，块中心离块边只有 2 个输出像素（4 个输入像素），取样核比双线性宽的
 *     缩放器会把邻块的颜色带进来；缩到 3/4 时块长 6 像素，块中心离块边 3 个输出像素。 */
static void
d12v_vproc_scale(D12V_CTX *c)
{
   D12V_VP_CFG cfg[2];

   d12v_pure_vp_cfg(&cfg[0], "vproc_scale.down", D12V_VP_NV12, D12V_VP_BGRA, 128u, 128u, 96u, 96u, VPR_M601,
                    VPR_LIMITED);
   d12v_pure_vp_cfg(&cfg[1], "vproc_scale.up", D12V_VP_NV12, D12V_VP_BGRA, 64u, 64u, 128u, 128u, VPR_M601, VPR_LIMITED);
   d12v_vp_judge(c, cfg, 2u, 0);
}

/* 顺时针 90°、180°、270° 与水平、垂直镜像，各一个配置 */
static void
d12v_vproc_rotate_mirror(D12V_CTX *c)
{
   static const char *const names[5] = { "vproc_rotate_mirror.rot90", "vproc_rotate_mirror.rot180",
                                         "vproc_rotate_mirror.rot270", "vproc_rotate_mirror.flip_h",
                                         "vproc_rotate_mirror.flip_v" };
   D12V_VP_CFG cfg[5];

   for (unsigned i = 0; i < 5u; i++)
      d12v_pure_vp_cfg(&cfg[i], names[i], D12V_VP_NV12, D12V_VP_BGRA, 64u, 64u, 64u, 64u, VPR_M601, VPR_LIMITED);
   cfg[0].rot = 1u;
   cfg[1].rot = 2u;
   cfg[2].rot = 3u;
   cfg[3].flip_h = 1;
   cfg[4].flip_v = 1;
   d12v_vp_judge(c, cfg, 5u, 0);
}

/* 输入输出都是 128×128（解码探针是 64×64，矩形边长 32；这里矩形边长取 64 与 96，理由见 vproc_scale 的
 * 第一条）。源矩形 (0,0)-(64,64) → 目标矩形 (32,32)-(96,96)，平移不缩放，矩形之外不判；整帧缩到 3/4 放进
 * 目标矩形 (16,16)-(112,112)，矩形之外是背景色 (128,0,128)，alpha 填充取背景色的 A（1.0），输出的 A 通道
 * 判 255 */
static void
d12v_vproc_rect_bg(D12V_CTX *c)
{
   D12V_VP_CFG cfg[2];

   d12v_pure_vp_cfg(&cfg[0], "vproc_rect_bg.src_dst_rect", D12V_VP_NV12, D12V_VP_BGRA, 128u, 128u, 128u, 128u,
                    VPR_M601, VPR_LIMITED);
   cfg[0].s[0].use_src = 1;
   SetRect(&cfg[0].s[0].src, 0, 0, 64, 64);
   cfg[0].s[0].use_dst = 1;
   SetRect(&cfg[0].s[0].dst, 32, 32, 96, 96);
   d12v_pure_vp_cfg(&cfg[1], "vproc_rect_bg.background", D12V_VP_NV12, D12V_VP_BGRA, 128u, 128u, 128u, 128u, VPR_M601,
                    VPR_LIMITED);
   cfg[1].s[0].use_dst = 1;
   SetRect(&cfg[1].s[0].dst, 16, 16, 112, 112);
   cfg[1].use_bg = 1;
   cfg[1].bg[0] = 128u;
   cfg[1].bg[1] = 0u;
   cfg[1].bg[2] = 128u;
   cfg[1].check_alpha = 1;
   cfg[1].want_alpha = 255u;
   d12v_vp_judge(c, cfg, 2u, 0);
}

static void
d12v_vproc_p010_in(D12V_CTX *c)
{
   d12v_vproc_one(c, "vproc_p010_in", DXGI_FORMAT_P010, D12V_VP_BGRA, VPR_M601, VPR_LIMITED);
}

static void
d12v_vproc_yuy2_in(D12V_CTX *c)
{
   d12v_vproc_one(c, "vproc_yuy2_in", DXGI_FORMAT_YUY2, D12V_VP_BGRA, VPR_M601, VPR_LIMITED);
}

static void
d12v_vproc_ayuv_in(D12V_CTX *c)
{
   d12v_vproc_one(c, "vproc_ayuv_in", DXGI_FORMAT_AYUV, D12V_VP_BGRA, VPR_M601, VPR_LIMITED);
}

static void
d12v_vproc_rgb_in(D12V_CTX *c)
{
   d12v_vproc_one(c, "vproc_rgb_in", D12V_VP_BGRA, D12V_VP_BGRA, VPR_M601, VPR_LIMITED);
}

/* BGRA → NV12，输出取 BT.601 有限范围 */
static void
d12v_vproc_nv12_out(D12V_CTX *c)
{
   d12v_vproc_one(c, "vproc_nv12_out", D12V_VP_BGRA, D12V_VP_NV12, VPR_M601, VPR_LIMITED);
}

/* 两路叠层：第 0 路铺满整幅，第 1 路块色错一位、只把自己的右半幅画到输出的右半幅；平面 alpha 0.5
 * 一路：与黑色背景混合，混合在 gamma 2.2 的线性上做（半幅的取值比直接减半大） */
static void
d12v_vproc_alpha_blend(D12V_CTX *c)
{
   D12V_VP_CFG cfg[2];

   d12v_pure_vp_cfg(&cfg[0], "vproc_alpha_blend.multi_stream", D12V_VP_NV12, D12V_VP_BGRA, 64u, 64u, 64u, 64u, VPR_M601,
                    VPR_LIMITED);
   cfg[0].streams = 2u;
   cfg[0].s[1].shift = 1u;
   cfg[0].s[1].use_src = 1;
   SetRect(&cfg[0].s[1].src, 32, 0, 64, 64);
   cfg[0].s[1].use_dst = 1;
   SetRect(&cfg[0].s[1].dst, 32, 0, 64, 64);
   d12v_pure_vp_cfg(&cfg[1], "vproc_alpha_blend.plane_0.5", D12V_VP_NV12, D12V_VP_BGRA, 64u, 64u, 64u, 64u, VPR_M601,
                    VPR_LIMITED);
   cfg[1].use_alpha = 1;
   cfg[1].alpha = 0.5f;
   d12v_vp_judge(c, cfg, 2u, 0);
}

/* bob 去隔行（VpE2eDeint）：一帧顶场优先的隔行 NV12，两场内容不同；两次 ProcessFrames1 的
 * OutputIndex 取 0、1，各应得到一场：0 是顶场的颜色，1 是底场的颜色。每条带的中心行、每 8 像素取一点。
 * 期望按本驱动的场取样算，超差按本驱动的取值判。 */
static void
d12v_vproc_bob(D12V_CTX *c)
{
   D12V_VP_ENV e;
   D12V_VP_CFG cfg;
   D12V_VP_RIG r;
   int own_n[2] = { 0, 0 }, other_n[2] = { 0, 0 }, points = 0;
   uint32_t first[2][3];
   int drawn = 1;

   memset(first, 0, sizeof(first));
   d12v_pure_vp_cfg(&cfg, "vproc_bob", D12V_VP_NV12, D12V_VP_BGRA, 64u, 64u, 64u, 64u, VPR_M601, VPR_LIMITED);
   if (!d12v_vp_env_open(c, &e)) {
      d12v_vp_env_close(&e);
      return;
   }
   if (!d12v_vp_rig_open(&e, &cfg, 1, &r))
      drawn = 0;
   for (UINT pass = 0; pass < 2u && drawn; pass++) {
      uint8_t *buf;

      if (!d12v_vp_rig_process(&e, &cfg, 1, pass, &r) || (buf = d12v_vp_rig_read(&e, &cfg, &r)) == NULL) {
         drawn = 0;
         break;
      }
      points = 0;
      for (UINT row = VPP_BLK / 2u; row < cfg.oh; row += VPP_BLK)
         for (UINT x = VPP_BLK / 2u; x < cfg.ow; x += VPP_BLK) {
            uint32_t got[3], a;

            d12v_pure_vp_got(cfg.out_fmt, cfg.ow, cfg.oh, buf, x, row, got, &a);
            if (points == 0) {
               first[pass][0] = got[0];
               first[pass][1] = got[1];
               first[pass][2] = got[2];
            }
            points++;
            for (uint32_t f = 0; f < 2u; f++) {
               uint8_t want[3];

               d12v_pure_vp_bob_want(row / VPP_BLK, f, want);
               if (!d12v_pure_vp_beyond(got[0], want[0]) && !d12v_pure_vp_beyond(got[1], want[1]) &&
                   !d12v_pure_vp_beyond(got[2], want[2])) {
                  if (f == pass)
                     own_n[pass]++;
                  else
                     other_n[pass]++;
               }
            }
         }
      free(buf);
      /* 第 0 条带：顶场是黑 (0,0,0)，底场是白 (255,255,255) */
      d12v_line(c, "output_index=%u (%s field) band_centers=%d match_this_field=%d match_other_field=%d px=4,4 "
                "got=%u,%u,%u (top field 0,0,0 bottom field 255,255,255)",
                pass, pass == 0u ? "top" : "bottom", points, own_n[pass], other_n[pass], first[pass][0], first[pass][1],
                first[pass][2]);
   }
   if (!drawn) {
      d12v_line(c, "config=%s result=not_drawn step=%s hr=0x%08lx %s", cfg.name, r.step != NULL ? r.step : "?",
                (unsigned long)r.hr, r.what);
      d12v_reject(c, r.step != NULL ? r.step : "?", r.hr);
   } else if (points == 0 || own_n[0] != points || own_n[1] != points) {
      d12v_own(c, 0, "bob output_index 0 matches top field %d/%d, output_index 1 matches bottom field %d/%d "
               "(matches the other field %d/%d, %d/%d)",
               own_n[0], points, own_n[1], points, other_n[0], points, other_n[1], points);
   }
   d12v_vp_rig_close(&r);
   d12v_vp_env_close(&e);
}

/* 亮度级别 32 与对比度级别 160 各一个配置；实际系数 = 级别 × PROCESS_SUPPORT 报的 Multiplier，
 * 期望按本驱动的滤镜定义（VprFilterRgb），超差按本驱动的取值判 */
static void
d12v_vproc_procamp(D12V_CTX *c)
{
   D12V_VP_CFG cfg[2];

   d12v_pure_vp_cfg(&cfg[0], "vproc_procamp.brightness", D12V_VP_NV12, D12V_VP_BGRA, 64u, 64u, 64u, 64u, VPR_M601,
                    VPR_LIMITED);
   cfg[0].use_bright = 1;
   cfg[0].bright_level = 32;
   d12v_pure_vp_cfg(&cfg[1], "vproc_procamp.contrast", D12V_VP_NV12, D12V_VP_BGRA, 64u, 64u, 64u, 64u, VPR_M601,
                    VPR_LIMITED);
   cfg[1].use_contrast = 1;
   cfg[1].contrast_level = 160;
   d12v_vp_judge(c, cfg, 2u, 1);
}

/* ---- 自定义去隔行（自适应与场序）共用助手与两项子测试 -------------------------- */

/* 一帧处理用到的过去/将来参考帧数组（长度按 VIDEO_PROCESS_REFERENCE_INFO 动态分配） */
typedef struct D12V_VP_REF_ARRAY {
   ID3D12Resource **res;
   UINT *sub;
   UINT count;
} D12V_VP_REF_ARRAY;

static void
d12v_vp_ref_free(D12V_VP_REF_ARRAY *a)
{
   free(a->res);
   free(a->sub);
   memset(a, 0, sizeof(*a));
}

static int
d12v_vp_ref_alloc(D12V_VP_REF_ARRAY *a, UINT count, D12V_VP_RIG *err)
{
   memset(a, 0, sizeof(*a));
   if (count == 0u)
      return 1;
   a->res = (ID3D12Resource **)calloc(count, sizeof(*a->res));
   a->sub = (UINT *)calloc(count, sizeof(*a->sub));
   if (a->res == NULL || a->sub == NULL) {
      d12v_vp_ref_free(a);
      return d12v_vp_stop(err, "reference_array", E_OUTOFMEMORY, "calloc(%u refs)", count);
   }
   a->count = count;
   return 1;
}

/* 静止 4 行周期 NV12 图样：亮度第 4k、4k+1 行 64，第 4k+2、4k+3 行 192；色度 128 */
static void
d12v_vp_custom_fill_stripe(UINT w, UINT h, uint8_t *buf)
{
   for (UINT row = 0u; row < h + h / 2u; row++) {
      if (row < h)
         memset(buf + (size_t)row * w, ((row & 3u) < 2u) ? 64 : 192, w);
      else
         memset(buf + (size_t)row * w, 128, w);
   }
}

/* 移动亮块 NV12 图样：灰底（亮度 64，色度 128），第 top_y 起 16 行里偶行在 8+16*frame、奇行在 16+16*frame
 * 宽 16 像素的亮块（亮度 192） */
static void
d12v_vp_custom_fill_order(UINT w, UINT h, UINT frame, UINT top_y, uint8_t *buf)
{
   const UINT xt = 8u + 16u * frame;
   const UINT xb = 16u + 16u * frame;

   for (UINT row = 0u; row < h + h / 2u; row++)
      memset(buf + (size_t)row * w, row < h ? 64 : 128, w);
   for (UINT row = top_y; row < top_y + 16u && row < h; row++) {
      const UINT base = ((row & 1u) == 0u) ? xt : xb;

      for (UINT x = 0u; x < 16u && base + x < w; x++)
         buf[(size_t)row * w + base + x] = 192u;
   }
}

/* 建一张 NV12 纹理并（buf 非空时）上传图样；buf 为 NULL 时带 ALLOW_RENDER_TARGET 作输出纹理 */
static int
d12v_vp_custom_tex(D12V_VP_ENV *e, UINT w, UINT h, const uint8_t *buf, D12V_TEX *tex, D12V_VP_RIG *err)
{
   const D3D12_RESOURCE_FLAGS flags = buf == NULL ? D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET : D3D12_RESOURCE_FLAG_NONE;
   const char *create_step = buf == NULL ? "create_output_texture" : "create_input_texture";
   const char *lay_step = buf == NULL ? "output_layout" : "input_layout";
   const size_t bytes = d12v_pure_vp_bytes(DXGI_FORMAT_NV12, w, h);
   D12V_LAYOUT lay;
   HRESULT hr;

   hr = d12v_tex_create(e->c->dev, DXGI_FORMAT_NV12, w, h, 1, flags, tex);
   if (FAILED(hr))
      return d12v_vp_stop(err, create_step, hr, "%ux%u NV12", w, h);
   d12v_tex_layout(e->c->dev, tex, 0, &lay);
   if (lay.packed_bytes != (UINT64)bytes)
      return d12v_vp_stop(err, lay_step, S_OK, "NV12 %ux%u packs to %llu bytes, expected %zu", w, h,
                          (unsigned long long)lay.packed_bytes, bytes);
   if (buf != NULL) {
      hr = d12v_tex_upload(e->c->dev, &e->cq, tex, 0, buf);
      if (FAILED(hr))
         return d12v_vp_stop(err, e->cq.step != NULL ? e->cq.step : "upload", hr, "NV12 %ux%u", w, h);
   }
   return 1;
}

static int
d12v_vp_custom_ref_info(D12V_CTX *c, const char *name, D3D12_VIDEO_PROCESS_DEINTERLACE_FLAGS mode,
                        D3D12_FEATURE_DATA_VIDEO_PROCESS_REFERENCE_INFO *ri, D12V_VP_RIG *err)
{
   const DXGI_RATIONAL rate = { 30u, 1u };
   HRESULT hr;

   memset(ri, 0, sizeof(*ri));
   ri->NodeIndex = 0u;
   ri->DeinterlaceMode = mode;
   ri->InputFrameRate = rate;
   ri->OutputFrameRate = rate;
   hr = c->vdev->lpVtbl->CheckFeatureSupport(c->vdev, D3D12_FEATURE_VIDEO_PROCESS_REFERENCE_INFO, ri, (UINT)sizeof(*ri));
   d12v_line(c, "config=%s reference_info deinterlace=0x%x hr=0x%08lx past=%u future=%u", name, (unsigned)mode,
             (unsigned long)hr, ri->PastFrames, ri->FutureFrames);
   if (FAILED(hr))
      return d12v_vp_stop(err, "reference_info", hr, "CheckFeatureSupport(VIDEO_PROCESS_REFERENCE_INFO) failed");
   return 1;
}

/* 查顶场优先 NV12->NV12 的 PROCESS_SUPPORT 与 CUSTOM 的 REFERENCE_INFO。
 * 返回 1 = 可继续，2 = 不报 CUSTOM（或对照缺 BOB）应 SKIP，0 = err 记下拒绝/失败步骤。 */
static int
d12v_vp_custom_probe(D12V_VP_ENV *e, const char *name, UINT w, UINT h, int need_bob,
                     D3D12_FEATURE_DATA_VIDEO_PROCESS_SUPPORT *sup,
                     D3D12_FEATURE_DATA_VIDEO_PROCESS_REFERENCE_INFO *ri, D12V_VP_RIG *err, char *skip_why,
                     size_t skip_sz)
{
   D12V_CTX *c = e->c;
   const DXGI_RATIONAL rate = { 30u, 1u };
   const DXGI_COLOR_SPACE_TYPE cs = DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P601;
   const D3D12_VIDEO_SIZE_RANGE *range;
   HRESULT hr;

   memset(sup, 0, sizeof(*sup));
   sup->NodeIndex = 0u;
   sup->InputSample.Width = w;
   sup->InputSample.Height = h;
   sup->InputSample.Format.Format = DXGI_FORMAT_NV12;
   sup->InputSample.Format.ColorSpace = cs;
   sup->InputFieldType = D3D12_VIDEO_FIELD_TYPE_INTERLACED_TOP_FIELD_FIRST;
   sup->InputStereoFormat = D3D12_VIDEO_FRAME_STEREO_FORMAT_NONE;
   sup->InputFrameRate = rate;
   sup->OutputFormat.Format = DXGI_FORMAT_NV12;
   sup->OutputFormat.ColorSpace = cs;
   sup->OutputStereoFormat = D3D12_VIDEO_FRAME_STEREO_FORMAT_NONE;
   sup->OutputFrameRate = rate;
   hr = c->vdev->lpVtbl->CheckFeatureSupport(c->vdev, D3D12_FEATURE_VIDEO_PROCESS_SUPPORT, sup, (UINT)sizeof(*sup));
   range = &sup->ScaleSupport.OutputSizeRange;
   d12v_line(c,
             "config=%s in=NV12 cs_in=%u out=NV12 cs_out=%u size=%ux%u->%ux%u field=%u support_hr=0x%08lx flags=0x%x "
             "feature=0x%x need=0x0 deinterlace=0x%x filter=0x%x need_filter=0x0 out_range=%ux%u..%ux%u",
             name, (unsigned)cs, (unsigned)cs, w, h, w, h,
             (unsigned)D3D12_VIDEO_FIELD_TYPE_INTERLACED_TOP_FIELD_FIRST, (unsigned long)hr, (unsigned)sup->SupportFlags,
             (unsigned)sup->FeatureSupport, (unsigned)sup->DeinterlaceSupport, (unsigned)sup->FilterSupport,
             range->MinWidth, range->MinHeight, range->MaxWidth, range->MaxHeight);
   if (FAILED(hr))
      return d12v_vp_stop(err, "process_support", hr, "CheckFeatureSupport(VIDEO_PROCESS_SUPPORT) failed");
   if ((sup->SupportFlags & D3D12_VIDEO_PROCESS_SUPPORT_FLAG_SUPPORTED) == 0)
      return d12v_vp_stop(err, "process_support", S_OK, "SupportFlags=0x%x without SUPPORTED for NV12 -> NV12",
                          (unsigned)sup->SupportFlags);
   if ((sup->DeinterlaceSupport & D3D12_VIDEO_PROCESS_DEINTERLACE_FLAG_CUSTOM) == 0) {
      snprintf(skip_why, skip_sz, "reason=custom_deinterlace_not_reported DeinterlaceSupport=0x%x",
               (unsigned)sup->DeinterlaceSupport);
      return 2;
   }
   if (need_bob && (sup->DeinterlaceSupport & D3D12_VIDEO_PROCESS_DEINTERLACE_FLAG_BOB) == 0) {
      snprintf(skip_why, skip_sz, "reason=bob_deinterlace_not_reported DeinterlaceSupport=0x%x",
               (unsigned)sup->DeinterlaceSupport);
      return 2;
   }
   if (w < range->MinWidth || w > range->MaxWidth || h < range->MinHeight || h > range->MaxHeight)
      return d12v_vp_stop(err, "process_scale", S_OK, "output %ux%u outside OutputSizeRange %ux%u..%ux%u", w, h,
                          range->MinWidth, range->MinHeight, range->MaxWidth, range->MaxHeight);
   if (!d12v_vp_custom_ref_info(c, name, D3D12_VIDEO_PROCESS_DEINTERLACE_FLAG_CUSTOM, ri, err))
      return 0;
   return 1;
}

static int
d12v_vp_custom_create_vp(D12V_CTX *c, const D3D12_FEATURE_DATA_VIDEO_PROCESS_SUPPORT *sup,
                         D3D12_VIDEO_PROCESS_DEINTERLACE_FLAGS deint, UINT past, UINT future, UINT w, UINT h,
                         ID3D12VideoProcessor **vp_out, D12V_VP_RIG *err)
{
   const DXGI_RATIONAL rate = { 30u, 1u };
   const DXGI_COLOR_SPACE_TYPE cs = DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P601;
   /* 去隔行不缩放，源与目标的尺寸范围都只写这一帧的 w×h。不照前十四项取 OutputSizeRange 的上限：运行时建处理器时
    * 按源尺寸范围的上限再查一次 PROCESS_SUPPORT，硬件去隔行有尺寸上限（本驱动的 IEP2 是 1920×1088），
    * 按 16384×16384 查时答复里没有 CUSTOM，CreateVideoProcessor 回 E_INVALIDARG。 */
   const D3D12_VIDEO_SIZE_RANGE range = { w, h, w, h };
   D3D12_VIDEO_PROCESS_INPUT_STREAM_DESC idesc;
   D3D12_VIDEO_PROCESS_OUTPUT_STREAM_DESC odesc;
   HRESULT hr;

   (void)sup;
   memset(&idesc, 0, sizeof(idesc));
   idesc.Format = DXGI_FORMAT_NV12;
   idesc.ColorSpace = cs;
   idesc.SourceAspectRatio.Numerator = 1u;
   idesc.SourceAspectRatio.Denominator = 1u;
   idesc.DestinationAspectRatio = idesc.SourceAspectRatio;
   idesc.FrameRate = rate;
   idesc.SourceSizeRange = range;
   idesc.DestinationSizeRange = range;
   idesc.StereoFormat = D3D12_VIDEO_FRAME_STEREO_FORMAT_NONE;
   idesc.FieldType = D3D12_VIDEO_FIELD_TYPE_INTERLACED_TOP_FIELD_FIRST;
   idesc.DeinterlaceMode = deint;
   idesc.NumPastFrames = past;
   idesc.NumFutureFrames = future;

   memset(&odesc, 0, sizeof(odesc));
   odesc.Format = DXGI_FORMAT_NV12;
   odesc.ColorSpace = cs;
   odesc.AlphaFillMode = D3D12_VIDEO_PROCESS_ALPHA_FILL_MODE_OPAQUE;
   odesc.BackgroundColor[3] = 1.0f;
   odesc.FrameRate = rate;

   hr = c->vdev->lpVtbl->CreateVideoProcessor(c->vdev, 0u, &odesc, 1u, &idesc, &IID_ID3D12VideoProcessor,
                                              (void **)vp_out);
   if (FAILED(hr) || *vp_out == NULL)
      return d12v_vp_stop(err, "create_video_processor", hr, "deint=0x%x past=%u future=%u NV12 -> NV12",
                          (unsigned)deint, past, future);
   return 1;
}

/* 往屏障数组追加一次 COMMON -> after 转换，同一资源只加一条（避免当前帧与夹在边界上的参考帧重复转换） */
static void
d12v_vp_custom_add_bar(D3D12_RESOURCE_BARRIER *bar, UINT *nb, UINT cap, ID3D12Resource *res,
                       D3D12_RESOURCE_STATES after)
{
   if (res == NULL)
      return;
   for (UINT i = 0; i < *nb; i++)
      if (bar[i].Transition.pResource == res)
         return;
   if (*nb >= cap)
      return;
   bar[*nb].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
   bar[*nb].Transition.pResource = res;
   bar[*nb].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
   bar[*nb].Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
   bar[*nb].Transition.StateAfter = after;
   (*nb)++;
}

/* 录一次带参考帧的 ProcessFrames1、等完，buf_out 非空时再读回输出 */
static int
d12v_vp_custom_step(D12V_VP_ENV *e, ID3D12VideoProcessor *vp, const D12V_TEX *out_tex, ID3D12Resource *cur,
                    const D12V_VP_REF_ARRAY *past, const D12V_VP_REF_ARRAY *fut, UINT w, UINT h, UINT output_index,
                    D12V_VP_RIG *err, uint8_t **buf_out)
{
   D12V_QUEUE *q = &e->pq;
   const UINT bar_cap = 2u + past->count + fut->count;
   D3D12_RESOURCE_BARRIER *bar = (D3D12_RESOURCE_BARRIER *)calloc(bar_cap, sizeof(*bar));
   D3D12_VIDEO_PROCESS_INPUT_STREAM_ARGUMENTS1 in;
   D3D12_VIDEO_PROCESS_OUTPUT_STREAM_ARGUMENTS out;
   UINT nb = 0u;
   HRESULT hr;

   if (bar == NULL)
      return d12v_vp_stop(err, "barrier", E_OUTOFMEMORY, "calloc(%u barriers)", bar_cap);
   d12v_vp_custom_add_bar(bar, &nb, bar_cap, out_tex->res, D3D12_RESOURCE_STATE_VIDEO_PROCESS_WRITE);
   d12v_vp_custom_add_bar(bar, &nb, bar_cap, cur, D3D12_RESOURCE_STATE_VIDEO_PROCESS_READ);
   for (UINT i = 0; i < past->count; i++)
      d12v_vp_custom_add_bar(bar, &nb, bar_cap, past->res[i], D3D12_RESOURCE_STATE_VIDEO_PROCESS_READ);
   for (UINT i = 0; i < fut->count; i++)
      d12v_vp_custom_add_bar(bar, &nb, bar_cap, fut->res[i], D3D12_RESOURCE_STATE_VIDEO_PROCESS_READ);

   memset(&in, 0, sizeof(in));
   in.InputStream[0].pTexture2D = cur;
   in.InputStream[0].Subresource = 0u;
   in.InputStream[0].ReferenceSet.NumPastFrames = past->count;
   in.InputStream[0].ReferenceSet.ppPastFrames = past->count != 0u ? past->res : NULL;
   in.InputStream[0].ReferenceSet.pPastSubresources = past->count != 0u ? past->sub : NULL;
   in.InputStream[0].ReferenceSet.NumFutureFrames = fut->count;
   in.InputStream[0].ReferenceSet.ppFutureFrames = fut->count != 0u ? fut->res : NULL;
   in.InputStream[0].ReferenceSet.pFutureSubresources = fut->count != 0u ? fut->sub : NULL;
   in.Transform.SourceRectangle.right = (LONG)w;
   in.Transform.SourceRectangle.bottom = (LONG)h;
   in.Transform.DestinationRectangle = in.Transform.SourceRectangle;
   in.Transform.Orientation = D3D12_VIDEO_PROCESS_ORIENTATION_DEFAULT;
   in.Flags = D3D12_VIDEO_PROCESS_INPUT_STREAM_FLAG_NONE;
   in.RateInfo.OutputIndex = output_index;
   in.RateInfo.InputFrameOrField = 0u;
   in.AlphaBlending.Alpha = 1.0f;
   in.FieldType = D3D12_VIDEO_FIELD_TYPE_INTERLACED_TOP_FIELD_FIRST;

   memset(&out, 0, sizeof(out));
   out.OutputStream[0].pTexture2D = out_tex->res;
   out.OutputStream[0].Subresource = 0u;
   out.TargetRectangle = in.Transform.SourceRectangle;

   hr = d12v_queue_begin(q);
   if (FAILED(hr)) {
      free(bar);
      return d12v_vp_stop(err, q->step, hr, "video process list");
   }
   q->proc->lpVtbl->ResourceBarrier(q->proc, nb, bar);
   q->proc->lpVtbl->ProcessFrames1(q->proc, vp, &out, 1u, &in);
   for (UINT i = 0; i < nb; i++) {
      const D3D12_RESOURCE_STATES t = bar[i].Transition.StateBefore;

      bar[i].Transition.StateBefore = bar[i].Transition.StateAfter;
      bar[i].Transition.StateAfter = t;
   }
   q->proc->lpVtbl->ResourceBarrier(q->proc, nb, bar);
   free(bar);
   hr = d12v_queue_finish(q);
   if (FAILED(hr))
      return d12v_vp_stop(err, q->step != NULL ? q->step : "process_frames", hr, "ProcessFrames1 output_index=%u",
                          output_index);
   if (buf_out != NULL) {
      const size_t bytes = d12v_pure_vp_bytes(DXGI_FORMAT_NV12, w, h);
      uint8_t *rb = (uint8_t *)malloc(bytes);

      if (rb == NULL)
         return d12v_vp_stop(err, "readback", E_OUTOFMEMORY, "malloc(%zu)", bytes);
      hr = d12v_tex_readback(e->c->dev, &e->cq, out_tex, 0, rb);
      if (FAILED(hr)) {
         free(rb);
         return d12v_vp_stop(err, e->cq.step != NULL ? e->cq.step : "readback", hr, "output %ux%u NV12", w, h);
      }
      *buf_out = rb;
   }
   return 1;
}

/* 自定义去隔行：128×64 NV12 静止 4 行周期条纹，按 REFERENCE_INFO 给过去与将来参考帧，连续 5 帧每帧输出
 * OutputIndex 0、1；第 5 帧两次输出要补出的行与原值之差不大于 BOB 对同一帧差的一半（vp_deint_adaptive） */
static void
d12v_vproc_deint_custom(D12V_CTX *c)
{
   const UINT W = 128u, H = 64u, Frames = 5u, Rows = 32u;
   const size_t bytes = d12v_pure_vp_bytes(DXGI_FORMAT_NV12, W, H);
   D12V_VP_ENV e;
   D12V_VP_RIG err;
   D3D12_FEATURE_DATA_VIDEO_PROCESS_SUPPORT sup;
   D3D12_FEATURE_DATA_VIDEO_PROCESS_REFERENCE_INFO ri, ri_bob;
   ID3D12VideoProcessor *vp = NULL, *bob_vp = NULL;
   D12V_TEX tex[3], out_tex;
   D12V_VP_REF_ARRAY past, fut, bob_past, bob_fut;
   uint8_t *pat = NULL;
   uint8_t gotA[2][32][8], gotB[2][32][8];
   UINT nrows[2];
   char skip_why[160];
   int probe_rc, drawn = 0, judged = 0, badA = 0, badB = 0;

   memset(&err, 0, sizeof(err));
   memset(tex, 0, sizeof(tex));
   memset(&out_tex, 0, sizeof(out_tex));
   memset(&past, 0, sizeof(past));
   memset(&fut, 0, sizeof(fut));
   memset(&bob_past, 0, sizeof(bob_past));
   memset(&bob_fut, 0, sizeof(bob_fut));
   memset(gotA, 0, sizeof(gotA));
   memset(gotB, 0, sizeof(gotB));
   memset(nrows, 0, sizeof(nrows));
   skip_why[0] = '\0';

   if (!d12v_vp_env_open(c, &e)) {
      d12v_vp_env_close(&e);
      return;
   }
   probe_rc = d12v_vp_custom_probe(&e, "vproc_deint_custom", W, H, 1, &sup, &ri, &err, skip_why, sizeof(skip_why));
   if (probe_rc == 2) {
      d12v_skip(c, "%s", skip_why);
      goto done;
   }
   if (probe_rc == 0)
      goto fail_step;
   if (!d12v_vp_custom_ref_info(c, "vproc_deint_custom.bob", D3D12_VIDEO_PROCESS_DEINTERLACE_FLAG_BOB, &ri_bob, &err))
      goto fail_step;
   if (!d12v_vp_custom_create_vp(c, &sup, D3D12_VIDEO_PROCESS_DEINTERLACE_FLAG_CUSTOM, ri.PastFrames, ri.FutureFrames,
                                 W, H, &vp, &err) ||
       !d12v_vp_custom_create_vp(c, &sup, D3D12_VIDEO_PROCESS_DEINTERLACE_FLAG_BOB, ri_bob.PastFrames,
                                 ri_bob.FutureFrames, W, H, &bob_vp, &err))
      goto fail_step;

   pat = (uint8_t *)malloc(bytes);
   if (pat == NULL) {
      (void)d12v_vp_stop(&err, "input_pattern", E_OUTOFMEMORY, "malloc(%zu)", bytes);
      goto fail_step;
   }
   d12v_vp_custom_fill_stripe(W, H, pat);
   for (UINT i = 0; i < 3u; i++)
      if (!d12v_vp_custom_tex(&e, W, H, pat, &tex[i], &err))
         goto fail_step;
   free(pat);
   pat = NULL;
   if (!d12v_vp_custom_tex(&e, W, H, NULL, &out_tex, &err))
      goto fail_step;

   if (!d12v_vp_ref_alloc(&past, ri.PastFrames, &err) || !d12v_vp_ref_alloc(&fut, ri.FutureFrames, &err) ||
       !d12v_vp_ref_alloc(&bob_past, ri_bob.PastFrames, &err) || !d12v_vp_ref_alloc(&bob_fut, ri_bob.FutureFrames, &err))
      goto fail_step;
   for (UINT i = 0; i < past.count; i++)
      past.res[i] = tex[0].res;
   for (UINT i = 0; i < fut.count; i++)
      fut.res[i] = tex[2].res;
   for (UINT i = 0; i < bob_past.count; i++)
      bob_past.res[i] = tex[0].res;
   for (UINT i = 0; i < bob_fut.count; i++)
      bob_fut.res[i] = tex[2].res;

   for (UINT frame = 0u; frame < Frames; frame++) {
      for (UINT pass = 0u; pass < 2u; pass++) {
         uint8_t *p = NULL;
         uint8_t **want_buf = frame == Frames - 1u ? &p : NULL;

         if (!d12v_vp_custom_step(&e, vp, &out_tex, tex[1].res, &past, &fut, W, H, pass, &err, want_buf))
            goto fail_step;
         if (p != NULL) {
            UINT n = 0u;

            for (UINT k = 0u; k < H / 4u; k++)
               for (UINT j = 0u; j < 2u && n < Rows; j++, n++) {
                  const UINT row = k * 4u + (pass == 0u ? 1u + 2u * j : 2u * j);

                  for (UINT x = 0u; x < 8u; x++)
                     gotA[pass][n][x] = p[(size_t)row * W + 8u + 16u * x];
               }
            nrows[pass] = n;
            free(p);
         }
      }
   }

   for (UINT pass = 0u; pass < 2u; pass++) {
      uint8_t *p = NULL;
      UINT n = 0u;

      if (!d12v_vp_custom_step(&e, bob_vp, &out_tex, tex[1].res, &bob_past, &bob_fut, W, H, pass, &err, &p))
         goto fail_step;
      for (UINT k = 0u; k < H / 4u; k++)
         for (UINT j = 0u; j < 2u && n < Rows; j++, n++) {
            const UINT row = k * 4u + (pass == 0u ? 1u + 2u * j : 2u * j);

            for (UINT x = 0u; x < 8u; x++)
               gotB[pass][n][x] = p[(size_t)row * W + 8u + 16u * x];
         }
      nrows[pass] = n;
      free(p);
   }
   drawn = 1;

   for (UINT pass = 0u; pass < 2u; pass++) {
      UINT n = 0u;

      for (UINT k = 0u; k < H / 4u; k++)
         for (UINT j = 0u; j < 2u && n < nrows[pass]; j++, n++) {
            const UINT row = k * 4u + (pass == 0u ? 1u + 2u * j : 2u * j);
            const uint32_t orig = ((row & 3u) < 2u) ? 64u : 192u;

            for (UINT x = 0u; x < 8u; x++) {
               const uint32_t a = gotA[pass][n][x], b = gotB[pass][n][x];
               const uint32_t da = a > orig ? a - orig : orig - a;
               const uint32_t db = b > orig ? b - orig : orig - b;

               if (db < 16u) {
                  badB++;
                  continue;
               }
               judged++;
               if (da * 2u > db) {
                  if (badA < 6)
                     d12v_line(c, "config=vproc_deint_custom OutputIndex=%u row=%u x=%u custom=%u bob=%u orig=%u",
                               pass, row, 8u + 16u * x, a, b, orig);
                  badA++;
               }
            }
         }
   }
   d12v_line(c, "config=vproc_deint_custom judged=%d bad_custom=%d bob_near_orig=%d row1_custom=%u,%u,%u,%u,%u,%u,%u,%u "
             "row1_bob=%u,%u,%u,%u,%u,%u,%u,%u",
             judged, badA, badB, gotA[0][0][0], gotA[0][0][1], gotA[0][0][2], gotA[0][0][3], gotA[0][0][4],
             gotA[0][0][5], gotA[0][0][6], gotA[0][0][7], gotB[0][0][0], gotB[0][0][1], gotB[0][0][2],
             gotB[0][0][3], gotB[0][0][4], gotB[0][0][5], gotB[0][0][6], gotB[0][0][7]);

fail_step:
   /* probe_rc 为 0 时 err 已记下拒绝步骤（能力查询失败、不置 SUPPORTED、输出尺寸越出范围、
    * REFERENCE_INFO 查询失败），与后面建对象、录制的失败一样要写原因，不能落到 PASS。 */
   if (!drawn && err.step != NULL) {
      d12v_line(c, "config=vproc_deint_custom result=not_drawn step=%s hr=0x%08lx %s", err.step,
                (unsigned long)err.hr, err.what);
      d12v_reject(c, err.step, err.hr);
   } else if (drawn && (judged == 0 || badA != 0)) {
      d12v_own(c, 0, "config=vproc_deint_custom judged=%d bad_custom=%d bob_near_orig=%d", judged, badA, badB);
   }
done:
   free(pat);
   d12v_vp_ref_free(&bob_fut);
   d12v_vp_ref_free(&bob_past);
   d12v_vp_ref_free(&fut);
   d12v_vp_ref_free(&past);
   d12v_tex_release(&out_tex);
   for (UINT i = 0; i < 3u; i++)
      d12v_tex_release(&tex[i]);
   if (bob_vp != NULL)
      bob_vp->lpVtbl->Release(bob_vp);
   if (vp != NULL)
      vp->lpVtbl->Release(vp);
   d12v_vp_env_close(&e);
}

/* 自定义去隔行场序：128×64 NV12 灰底上每帧移动一个 16×16 亮块，顶场与底场横向差 8 像素，第 3 帧
 * OutputIndex 0（顶场）与 1（底场）亮块的横向质心各落在对应场位置 ± 2（vp_deint_adaptive_order） */
static void
d12v_vproc_deint_custom_order(D12V_CTX *c)
{
   const UINT W = 128u, H = 64u, Frames = 5u, Judged = 3u, TopY = 24u;
   const size_t bytes = d12v_pure_vp_bytes(DXGI_FORMAT_NV12, W, H);
   D12V_VP_ENV e;
   D12V_VP_RIG err;
   D3D12_FEATURE_DATA_VIDEO_PROCESS_SUPPORT sup;
   D3D12_FEATURE_DATA_VIDEO_PROCESS_REFERENCE_INFO ri;
   ID3D12VideoProcessor *vp = NULL;
   D12V_TEX tex[5], out_tex;
   D12V_VP_REF_ARRAY past, fut;
   uint8_t *pat = NULL;
   uint32_t center[2] = { 0u, 0u }, pixels[2] = { 0u, 0u };
   const uint32_t top_x = 8u + 16u * Judged + 8u;
   const uint32_t bottom_x = 16u + 16u * Judged + 8u;
   char skip_why[160];
   int probe_rc, drawn = 0;

   memset(&err, 0, sizeof(err));
   memset(tex, 0, sizeof(tex));
   memset(&out_tex, 0, sizeof(out_tex));
   memset(&past, 0, sizeof(past));
   memset(&fut, 0, sizeof(fut));
   skip_why[0] = '\0';

   if (!d12v_vp_env_open(c, &e)) {
      d12v_vp_env_close(&e);
      return;
   }
   probe_rc =
       d12v_vp_custom_probe(&e, "vproc_deint_custom_order", W, H, 0, &sup, &ri, &err, skip_why, sizeof(skip_why));
   if (probe_rc == 2) {
      d12v_skip(c, "%s", skip_why);
      goto done;
   }
   if (probe_rc == 0)
      goto fail_step;
   if (!d12v_vp_custom_create_vp(c, &sup, D3D12_VIDEO_PROCESS_DEINTERLACE_FLAG_CUSTOM, ri.PastFrames, ri.FutureFrames,
                                 W, H, &vp, &err))
      goto fail_step;

   pat = (uint8_t *)malloc(bytes);
   if (pat == NULL) {
      (void)d12v_vp_stop(&err, "input_pattern", E_OUTOFMEMORY, "malloc(%zu)", bytes);
      goto fail_step;
   }
   for (UINT frame = 0u; frame < Frames; frame++) {
      d12v_vp_custom_fill_order(W, H, frame, TopY, pat);
      if (!d12v_vp_custom_tex(&e, W, H, pat, &tex[frame], &err))
         goto fail_step;
   }
   free(pat);
   pat = NULL;
   if (!d12v_vp_custom_tex(&e, W, H, NULL, &out_tex, &err))
      goto fail_step;
   if (!d12v_vp_ref_alloc(&past, ri.PastFrames, &err) || !d12v_vp_ref_alloc(&fut, ri.FutureFrames, &err))
      goto fail_step;

   for (UINT frame = 0u; frame < Frames; frame++) {
      for (UINT i = 0u; i < past.count; i++) {
         const UINT dist = past.count - i;

         past.res[i] = tex[frame >= dist ? frame - dist : 0u].res;
      }
      for (UINT i = 0u; i < fut.count; i++) {
         const UINT idx = frame + 1u + i < Frames ? frame + 1u + i : Frames - 1u;

         fut.res[i] = tex[idx].res;
      }
      for (UINT pass = 0u; pass < 2u; pass++) {
         uint8_t *p = NULL;
         uint8_t **want_buf = frame == Judged ? &p : NULL;

         if (!d12v_vp_custom_step(&e, vp, &out_tex, tex[frame].res, &past, &fut, W, H, pass, &err, want_buf))
            goto fail_step;
         if (p != NULL) {
            uint64_t sum = 0u;
            uint32_t n = 0u;

            for (UINT y = 0u; y < H; y++)
               for (UINT x = 0u; x < W; x++)
                  if (p[(size_t)y * W + x] >= 128u) {
                     sum += x;
                     n++;
                  }
            pixels[pass] = n;
            center[pass] = n != 0u ? (uint32_t)(sum / n) : 0u;
            free(p);
         }
      }
   }
   drawn = 1;
   d12v_line(c, "config=vproc_deint_custom_order frame=%u out0_x=%u px=%u want=%u..%u out1_x=%u px=%u want=%u..%u",
             Judged, center[0], pixels[0], top_x - 2u, top_x + 2u, center[1], pixels[1], bottom_x - 2u, bottom_x + 2u);

fail_step:
   /* 与 vproc_deint_custom 相同：probe_rc 为 0 时也要写拒绝步骤与 hr，不能落到 PASS。 */
   if (!drawn && err.step != NULL) {
      d12v_line(c, "config=vproc_deint_custom_order result=not_drawn step=%s hr=0x%08lx %s", err.step,
                (unsigned long)err.hr, err.what);
      d12v_reject(c, err.step, err.hr);
   } else if (drawn && (pixels[0] == 0u || pixels[1] == 0u || center[0] + 2u < top_x || center[0] > top_x + 2u ||
                        center[1] + 2u < bottom_x || center[1] > bottom_x + 2u)) {
      d12v_own(c, 0, "config=vproc_deint_custom_order out0_x=%u (want %u+-2 px=%u) out1_x=%u (want %u+-2 px=%u)",
               center[0], top_x, pixels[0], center[1], bottom_x, pixels[1]);
   }
done:
   free(pat);
   d12v_vp_ref_free(&fut);
   d12v_vp_ref_free(&past);
   d12v_tex_release(&out_tex);
   for (UINT i = 0; i < Frames; i++)
      d12v_tex_release(&tex[i]);
   if (vp != NULL)
      vp->lpVtbl->Release(vp);
   d12v_vp_env_close(&e);
}

static const D12V_SUBTEST d12v_vproc_tests[] = {
   { "vproc_nv12_bgra_601", d12v_vproc_nv12_bgra_601 },
   { "vproc_nv12_bgra_709", d12v_vproc_nv12_bgra_709 },
   { "vproc_full_range", d12v_vproc_full_range },
   { "vproc_scale", d12v_vproc_scale },
   { "vproc_rotate_mirror", d12v_vproc_rotate_mirror },
   { "vproc_rect_bg", d12v_vproc_rect_bg },
   { "vproc_p010_in", d12v_vproc_p010_in },
   { "vproc_yuy2_in", d12v_vproc_yuy2_in },
   { "vproc_ayuv_in", d12v_vproc_ayuv_in },
   { "vproc_rgb_in", d12v_vproc_rgb_in },
   { "vproc_nv12_out", d12v_vproc_nv12_out },
   { "vproc_alpha_blend", d12v_vproc_alpha_blend },
   { "vproc_bob", d12v_vproc_bob },
   { "vproc_procamp", d12v_vproc_procamp },
   { "vproc_deint_custom", d12v_vproc_deint_custom },
   { "vproc_deint_custom_order", d12v_vproc_deint_custom_order },
};

static const D12V_GROUP d12v_vproc_group = {
   "-vproc",
   d12v_vproc_tests,
   (unsigned)(sizeof(d12v_vproc_tests) / sizeof(d12v_vproc_tests[0])),
};

#endif /* D3D12PROBE_VPROC_H */
