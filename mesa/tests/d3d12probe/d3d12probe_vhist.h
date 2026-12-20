/*
 * d3d12probe_vhist.h —— -vhist：解码直方图与解码时转换（模块文档
 * docs\video\testing\d3d12probe-video\）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：VID-TEST-D12V
 *
 * 本文件是 d3d12probe.c 的一部分，在 d3d12probe_vdec.h 之后被包含，不单独编译。
 * 全部离屏：解码输出与直方图缓冲都读回在 CPU 上比，不建窗口，不在屏幕上绘制。
 *
 * 四项：
 *   vhist_caps   能力回答。类 18 对 H.264 NV12 与 HEVC Main10 P010 的 1920×1080
 *                答分量 0x7、256 个分箱、32 位计数；类 3 对 H.264 NV12 → NV12
 *                的 1920×1080 → 960×540 答支持、范围 2×2～解码尺寸、只收偶数
 *                尺寸（0x2）；DECODE_SUPPORT 的 ConfigurationFlags 带
 *                POST_PROCESSING_SUPPORTED（0x2）。
 *   vhist_h264   解码 vdecprobe 的第一段 H.264（baseline 320×240，3 帧），每帧给
 *                Y、U、V 三个分量各一块直方图缓冲；读回后与 CPU 按同一帧的原生
 *                输出算的直方图逐箱相等（分箱是样值，色度按（宽 ÷ 2）×（高 ÷ 2））。
 *   vhist_hevc10 解码 HEVC Main10 一段（编码 320×256、一致性窗口裁到 320×240，
 *                P010，6 帧）同上，分箱是 16 位存储值右移 8 位。直方图的范围是
 *                解码器堆的 DecodeWidth × DecodeHeight（320×256），不是裁剪后的
 *                显示区，因此 CPU 一侧也按 320×256 计。
 *   vhist_conv   解码第一段 H.264，每帧开解码转换：参考纹理是数组的同一层，输出
 *                是另一张宽高各一半的 NV12 纹理。输出的亮度与 CPU 对原生输出做
 *                的 2×2 平均（四舍五入）比，最大差不超过 2、平均差不超过 0.5，
 *                色度平均差不超过 2。参考纹理每次都给：API 说明没有写参考纹理
 *                可以为空，D3D12 运行时对参考为空的 DecodeFrame1 不转给驱动，
 *                关命令表时回 E_INVALIDARG（见模块文档 design.md 的 `-vhist`
 *                一节）。
 *
 * 解码路径复用 d3d12probe_vdec.h 的公共部分：d12v_dec_open、d12v_dec_stage、
 * d12v_dec_begin、d12v_dec_end 与读回。一帧的录制在本文件另有一份：本项要调
 * ID3D12VideoDecodeCommandList1::DecodeFrame1，并把转换参数、直方图缓冲与另一张
 * 输出纹理的屏障一起录进去；帧参数的次序与 d12v_dec_record 相同。
 *
 * 判定（两层见 d3d12probe_video.h 文件头）：
 *   - 能力的读数、直方图的逐箱计数、转换输出与 CPU 参照的差都是本驱动的取值：
 *     本驱动的适配器上判 FAIL，别家显卡上写一行 INFO 并打 SKIP
 *     reason=driver_specific_value。
 *   - 本驱动不报直方图或转换时本驱动判 FAIL；别家显卡打 SKIP
 *     reason=hist_not_reported 或 reason=conv_not_reported。256 个分箱、分箱
 *     取样的位置与 2×2 平均的缩放滤波是本驱动执行的口径，别家显卡的分箱与
 *     滤波可以不同。
 *   - 其余（解码区域、profile、DECODE_SUPPORT、建对象、录制、执行、读回）按
 *     d3d12probe_vdec.h 公共解码路径的同一口径：被拒按"某一步被拒"判。
 */
#ifndef D3D12PROBE_VHIST_H
#define D3D12PROBE_VHIST_H

/* 直方图的取值与几何：256 个分箱、每个计数 32 位、一个分量 1024 字节，缓冲内
 * 各分量的起点按 D3D12_VIDEO_DECODE_MIN_HISTOGRAM_OFFSET_ALIGNMENT（256）对齐。
 * A 分量 NV12 与 P010 都没有，不用。 */
#define D12V_HIST_BINS 256u
#define D12V_HIST_COMPONENTS 3u
#define D12V_HIST_MASK_YUV 0x7u
#define D12V_HIST_COMPONENT_BYTES (D12V_HIST_BINS * 4u)
#define D12V_HIST_BUFFER_BYTES (D12V_HIST_COMPONENT_BYTES * D12V_HIST_COMPONENTS)
_Static_assert(D12V_HIST_COMPONENT_BYTES % 256u == 0u,
               "a component histogram starts at a 256-byte aligned offset");

/* 解码时转换两侧的颜色空间：本项只换尺寸、不换颜色空间，两侧取同一个。BT.709
 * 有限范围是 H.264 的常见取值，也是本驱动与 -vproc 共用的格式对判定接受的取值。 */
#define D12V_HIST_CONV_COLOR_SPACE DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709

/* 转换输出的容差（8 位码值）：亮度最大差与平均差、色度的平均差。依据见
 * docs\video\testing\d3d12probe-video\design.md 的 `-vhist` 一节。 */
#define D12V_HIST_CONV_Y_MAX 2u
#define D12V_HIST_CONV_Y_MEAN 0.5
#define D12V_HIST_CONV_UV_MEAN 2.0

/* ---- 能力查询 ------------------------------------------------------------------ */

/* 类 18（DECODE_HISTOGRAM）：按 Y、U、V 三个分量查一次，打印读数并交出回答。
 * SDK 与 DDI 两侧的 Components 都是出参，但 API 说明把它写作"要查的分量"，
 * 因此输入时先置 Y、U、V 三位，两种读法的实现都能收到要求。 */
static HRESULT
d12v_hist_query(D12V_CTX *c, const GUID *profile, const char *pname, DXGI_FORMAT fmt, UINT w, UINT h,
                UINT *components, UINT *bins, UINT *bits)
{
   D3D12_FEATURE_DATA_VIDEO_DECODE_HISTOGRAM q;
   char fb[16];
   HRESULT hr;

   memset(&q, 0, sizeof(q));
   q.NodeIndex = 0;
   q.DecodeProfile = *profile;
   q.Width = w;
   q.Height = h;
   q.DecodeFormat = fmt;
   q.Components = (D3D12_VIDEO_DECODE_HISTOGRAM_COMPONENT_FLAGS)D12V_HIST_MASK_YUV;
   hr = c->vdev->lpVtbl->CheckFeatureSupport(c->vdev, D3D12_FEATURE_VIDEO_DECODE_HISTOGRAM, &q, (UINT)sizeof(q));
   *components = (UINT)q.Components;
   *bins = q.BinCount;
   *bits = q.CounterBitDepth;
   d12v_line(c, "DECODE_HISTOGRAM profile=%s format=%s size=%ux%u hr=0x%08lx components=0x%x bins=%u bits=%u",
             pname, d12v_format_text(fmt, fb, sizeof(fb)), w, h, (unsigned long)hr, *components, *bins, *bits);
   return hr;
}

/* 类 3（DECODE_CONVERSION_SUPPORT）：查一组输入输出，打印读数。 */
static HRESULT
d12v_hist_query_conv(D12V_CTX *c, const GUID *profile, const char *pname, DXGI_FORMAT in_fmt, UINT in_w,
                     UINT in_h, DXGI_FORMAT out_fmt, UINT out_w, UINT out_h,
                     D3D12_FEATURE_DATA_VIDEO_DECODE_CONVERSION_SUPPORT *cv)
{
   char ib[16], ob[16];
   HRESULT hr;

   memset(cv, 0, sizeof(*cv));
   cv->NodeIndex = 0;
   cv->Configuration.DecodeProfile = *profile;
   cv->Configuration.BitstreamEncryption = D3D12_BITSTREAM_ENCRYPTION_TYPE_NONE;
   cv->Configuration.InterlaceType = D3D12_VIDEO_FRAME_CODED_INTERLACE_TYPE_NONE;
   cv->DecodeSample.Width = in_w;
   cv->DecodeSample.Height = in_h;
   cv->DecodeSample.Format.Format = in_fmt;
   cv->DecodeSample.Format.ColorSpace = D12V_HIST_CONV_COLOR_SPACE;
   cv->OutputFormat.Format = out_fmt;
   cv->OutputFormat.ColorSpace = D12V_HIST_CONV_COLOR_SPACE;
   cv->FrameRate.Numerator = 30;
   cv->FrameRate.Denominator = 1;
   hr = c->vdev->lpVtbl->CheckFeatureSupport(c->vdev, D3D12_FEATURE_VIDEO_DECODE_CONVERSION_SUPPORT, cv,
                                             (UINT)sizeof(*cv));
   d12v_line(c, "DECODE_CONVERSION_SUPPORT profile=%s %s->%s size=%ux%u out=%ux%u hr=0x%08lx support=0x%x "
                "range=%ux%u..%ux%u flags=0x%x",
             pname, d12v_format_text(in_fmt, ib, sizeof(ib)), d12v_format_text(out_fmt, ob, sizeof(ob)), in_w, in_h,
             out_w, out_h, (unsigned long)hr, (unsigned)cv->SupportFlags,
             cv->ScaleSupport.OutputSizeRange.MinWidth, cv->ScaleSupport.OutputSizeRange.MinHeight,
             cv->ScaleSupport.OutputSizeRange.MaxWidth, cv->ScaleSupport.OutputSizeRange.MaxHeight,
             (unsigned)cv->ScaleSupport.Flags);
   return hr;
}

/* vhist_caps：三项能力的读数。读数与本驱动的回答不符时本驱动判 FAIL、别家显卡
 * 写 INFO 与 SKIP（d12v_own）；查询本身失败的 hr 判通用项。 */
static void
d12v_hist_caps(D12V_CTX *c)
{
   D3D12_FEATURE_DATA_VIDEO_DECODE_CONVERSION_SUPPORT cv;
   D3D12_FEATURE_DATA_VIDEO_DECODE_SUPPORT ds;
   UINT comps = 0, bins = 0, bits = 0;
   HRESULT hr;

   if (!c->area.VideoDecodeSupport) {
      d12v_line(c, "skipped area_decode=0 area_hr=0x%08lx", (unsigned long)c->area_hr);
      d12v_reject(c, "decode_area", c->area_hr);
      return;
   }

   /* 类 18 两次：H.264 NV12 与 HEVC Main10 P010，都按 1920×1080。 */
   hr = d12v_hist_query(c, &D3D12_VIDEO_DECODE_PROFILE_H264, "H264", DXGI_FORMAT_NV12, 1920, 1080, &comps, &bins,
                        &bits);
   if (FAILED(hr) && !d12v_pure_hr_unsupported(hr))
      d12v_fail(c, "DECODE_HISTOGRAM profile=H264 hr=0x%08lx", (unsigned long)hr);
   else
      d12v_own(c, comps == D12V_HIST_MASK_YUV && bins == D12V_HIST_BINS && bits == 32u,
               "DECODE_HISTOGRAM profile=H264 components=0x%x/%u/%u want=0x7/256/32", comps, bins, bits);
   hr = d12v_hist_query(c, &D3D12_VIDEO_DECODE_PROFILE_HEVC_MAIN10, "HEVC10", DXGI_FORMAT_P010, 1920, 1080, &comps,
                        &bins, &bits);
   if (FAILED(hr) && !d12v_pure_hr_unsupported(hr))
      d12v_fail(c, "DECODE_HISTOGRAM profile=HEVC10 hr=0x%08lx", (unsigned long)hr);
   else
      d12v_own(c, comps == D12V_HIST_MASK_YUV && bins == D12V_HIST_BINS && bits == 32u,
               "DECODE_HISTOGRAM profile=HEVC10 components=0x%x/%u/%u want=0x7/256/32", comps, bins, bits);

   /* 类 3：H.264 NV12 1920×1080 → NV12 960×540，颜色空间两侧相同。 */
   hr = d12v_hist_query_conv(c, &D3D12_VIDEO_DECODE_PROFILE_H264, "H264", DXGI_FORMAT_NV12, 1920, 1080,
                             DXGI_FORMAT_NV12, 960, 540, &cv);
   if (FAILED(hr) && !d12v_pure_hr_unsupported(hr))
      d12v_fail(c, "DECODE_CONVERSION_SUPPORT hr=0x%08lx", (unsigned long)hr);
   else
      d12v_own(c, (cv.SupportFlags & D3D12_VIDEO_DECODE_CONVERSION_SUPPORT_FLAG_SUPPORTED) != 0 &&
                     cv.ScaleSupport.OutputSizeRange.MinWidth == 2u && cv.ScaleSupport.OutputSizeRange.MinHeight == 2u &&
                     cv.ScaleSupport.OutputSizeRange.MaxWidth == 1920u &&
                     cv.ScaleSupport.OutputSizeRange.MaxHeight == 1080u &&
                     cv.ScaleSupport.Flags == D3D12_VIDEO_SCALE_SUPPORT_FLAG_EVEN_DIMENSIONS_ONLY,
               "DECODE_CONVERSION_SUPPORT support=0x%x range=%ux%u..%ux%u flags=0x%x want=0x1 2x2..1920x1080 0x2",
               (unsigned)cv.SupportFlags, cv.ScaleSupport.OutputSizeRange.MinWidth,
               cv.ScaleSupport.OutputSizeRange.MinHeight, cv.ScaleSupport.OutputSizeRange.MaxWidth,
               cv.ScaleSupport.OutputSizeRange.MaxHeight, (unsigned)cv.ScaleSupport.Flags);

   /* DECODE_SUPPORT 的配置位：带 POST_PROCESSING_SUPPORTED（0x2）时应用才会给
    * 转换参数与直方图缓冲。 */
   memset(&ds, 0, sizeof(ds));
   ds.NodeIndex = 0;
   ds.Configuration.DecodeProfile = D3D12_VIDEO_DECODE_PROFILE_H264;
   ds.Configuration.BitstreamEncryption = D3D12_BITSTREAM_ENCRYPTION_TYPE_NONE;
   ds.Configuration.InterlaceType = D3D12_VIDEO_FRAME_CODED_INTERLACE_TYPE_NONE;
   ds.Width = 1920;
   ds.Height = 1080;
   ds.DecodeFormat = DXGI_FORMAT_NV12;
   ds.FrameRate.Numerator = 30;
   ds.FrameRate.Denominator = 1;
   hr = c->vdev->lpVtbl->CheckFeatureSupport(c->vdev, D3D12_FEATURE_VIDEO_DECODE_SUPPORT, &ds, (UINT)sizeof(ds));
   d12v_line(c, "DECODE_SUPPORT profile=H264 format=NV12 size=1920x1080 hr=0x%08lx support=0x%x config=0x%x tier=%u",
             (unsigned long)hr, (unsigned)ds.SupportFlags, (unsigned)ds.ConfigurationFlags, (unsigned)ds.DecodeTier);
   if (FAILED(hr))
      d12v_fail(c, "DECODE_SUPPORT hr=0x%08lx", (unsigned long)hr);
   else
      d12v_own(c, (ds.ConfigurationFlags & D3D12_VIDEO_DECODE_CONFIGURATION_FLAG_POST_PROCESSING_SUPPORTED) != 0,
               "DECODE_SUPPORT config=0x%x want bit 0x2", (unsigned)ds.ConfigurationFlags);
}

/* ---- 直方图缓冲与 CPU 参照 ------------------------------------------------------ */

/* 建立一个直方图缓冲：默认堆、带 ALLOW_UNORDERED_ACCESS（写它的是解码之后的内部
 * 计算着色器），内容每帧由驱动清零，初值无关。失败时把一步记进会话。 */
static HRESULT
d12v_hist_buffer(D12V_DEC *d, ID3D12Resource **out)
{
   const HRESULT hr = d12p_buffer_create(d->dev, D3D12_HEAP_TYPE_DEFAULT, D12V_HIST_BUFFER_BYTES,
                                        D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, out);

   if (FAILED(hr))
      d12v_dec_step(d, "hist_buffer", hr);
   return hr;
}

/* 把直方图缓冲整块读回到 CPU（D12V_HIST_BUFFER_BYTES 字节）。 */
static HRESULT
d12v_hist_read(D12V_DEC *d, ID3D12Resource *hb, void *out)
{
   ID3D12Resource *rb = NULL;
   D3D12_RANGE range;
   void *map = NULL;
   HRESULT hr = d12p_buffer_create(d->dev, D3D12_HEAP_TYPE_READBACK, D12V_HIST_BUFFER_BYTES,
                                   D3D12_RESOURCE_FLAG_NONE, &rb);

   if (FAILED(hr)) {
      d12v_dec_step(d, "hist_readback_buffer", hr);
      return hr;
   }
   hr = d12v_queue_begin(&d->cq);
   if (SUCCEEDED(hr)) {
      d->cq.gfx->lpVtbl->CopyBufferRegion(d->cq.gfx, rb, 0, hb, 0, D12V_HIST_BUFFER_BYTES);
      hr = d12v_queue_finish(&d->cq);
   }
   if (FAILED(hr))
      d12v_dec_take_queue_step(d, &d->cq, "hist_readback", hr);
   if (SUCCEEDED(hr)) {
      range.Begin = 0;
      range.End = D12V_HIST_BUFFER_BYTES;
      hr = rb->lpVtbl->Map(rb, 0, &range, &map);
      if (FAILED(hr)) {
         d12v_dec_step(d, "hist_readback_map", hr);
      } else {
         memcpy(out, map, D12V_HIST_BUFFER_BYTES);
         range.End = 0;
         rb->lpVtbl->Unmap(rb, 0, &range);
      }
   }
   rb->lpVtbl->Release(rb);
   return hr;
}

/* 一个分量的 CPU 直方图：plane 是这一分量在紧凑读回里的起点，row_bytes 是行距，
 * samples 是每行的样本数，rows 是行数，bytes 是每个样本的字节数，stride 是同一
 * 分量相邻样本的字节距离（色度平面里 U 与 V 交织），shift 是分箱前的右移。 */
static void
d12v_hist_cpu(const uint8_t *plane, size_t row_bytes, uint32_t samples, uint32_t rows, uint32_t bytes,
              uint32_t stride, uint32_t shift, uint32_t *hist)
{
   memset(hist, 0, D12V_HIST_BINS * sizeof(hist[0]));
   for (uint32_t y = 0; y < rows; y++) {
      const uint8_t *row = plane + (size_t)y * row_bytes;

      for (uint32_t x = 0; x < samples; x++) {
         const uint8_t *p = row + (size_t)x * stride;
         const uint32_t v = bytes == 2u ? (uint32_t)p[0] | ((uint32_t)p[1] << 8) : (uint32_t)p[0];

         hist[v >> shift]++;
      }
   }
}

/* 解码列表的 1 版接口（DecodeFrame1 在这里）。取不到时把一步记进会话并回 NULL。 */
static ID3D12VideoDecodeCommandList1 *
d12v_hist_list1(D12V_DEC *d)
{
   ID3D12VideoDecodeCommandList1 *l1 = NULL;
   const HRESULT hr = d->dq.dec->lpVtbl->QueryInterface(d->dq.dec, &IID_ID3D12VideoDecodeCommandList1, (void **)&l1);

   if (FAILED(hr)) {
      d12v_dec_step(d, "decode_list1", hr);
      return NULL;
   }
   return l1;
}

/* 把直接队列上一次读回失败记进会话（tex_readback 只写队列的一步）。 */
static void
d12v_hist_take_queue(D12V_DEC *d, const char *fallback)
{
   d12v_dec_take_queue_step(d, &d->cq, fallback, FAILED(d->cq.hr) ? d->cq.hr : E_FAIL);
}

/* ---- 一帧的录制（DecodeFrame1） ------------------------------------------------- */

/* 录一帧：码流转 VIDEO_DECODE_READ；数组各层按这一帧的用途转换（解码要写的那一层
 * 写、别的层读；开转换时写的是转换参数里的参考纹理那一层）；开转换时输出纹理的两个
 * 平面转 VIDEO_DECODE_WRITE；给了直方图缓冲时它整块转 VIDEO_DECODE_WRITE。
 * DecodeFrame1 之后全部转回 COMMON。帧参数的次序与 d12v_dec_record 相同。 */
static void
d12v_hist_record(D12V_DEC *d, ID3D12VideoDecodeCommandList1 *l1, const D12V_DEC_FRAME *f, ID3D12Resource *out_tex,
                 UINT out_sub, const D3D12_VIDEO_DECODE_CONVERSION_ARGUMENTS1 *conv,
                 const D3D12_VIDEO_DECODE_OUTPUT_HISTOGRAM *hg)
{
   D3D12_RESOURCE_BARRIER b[1u + D12V_DEC_MAX_LAYERS * D12V_MAX_PLANES + D12V_MAX_PLANES + 1u];
   D3D12_VIDEO_DECODE_INPUT_STREAM_ARGUMENTS in;
   D3D12_VIDEO_DECODE_OUTPUT_STREAM_ARGUMENTS1 out;
   const int conv_on = conv != NULL;
   unsigned nb = 0;

   memset(&b[0], 0, sizeof(b[0]));
   b[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
   b[0].Transition.pResource = d->stream;
   b[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
   b[0].Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
   b[0].Transition.StateAfter = D3D12_RESOURCE_STATE_VIDEO_DECODE_READ;
   nb = 1;
   for (UINT l = 0; l < d->layers; l++)
      nb += d12v_dec_layer_barriers(d, l,
                                    l == f->layer ? D3D12_RESOURCE_STATE_VIDEO_DECODE_WRITE
                                                  : D3D12_RESOURCE_STATE_VIDEO_DECODE_READ,
                                    1, &b[nb]);
   if (conv_on) {
      /* 转换的输出纹理只有一层，两个平面的子资源号从 out_sub 起连续。 */
      for (unsigned p = 0; p < D12V_MAX_PLANES; p++) {
         memset(&b[nb], 0, sizeof(b[nb]));
         b[nb].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
         b[nb].Transition.pResource = out_tex;
         b[nb].Transition.Subresource = out_sub + p;
         b[nb].Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
         b[nb].Transition.StateAfter = D3D12_RESOURCE_STATE_VIDEO_DECODE_WRITE;
         nb++;
      }
   }
   if (hg != NULL && hg[0].pBuffer != NULL) {
      memset(&b[nb], 0, sizeof(b[nb]));
      b[nb].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
      b[nb].Transition.pResource = hg[0].pBuffer;
      b[nb].Transition.Subresource = 0;
      b[nb].Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
      b[nb].Transition.StateAfter = D3D12_RESOURCE_STATE_VIDEO_DECODE_WRITE;
      nb++;
   }
   d->dq.dec->lpVtbl->ResourceBarrier(d->dq.dec, nb, b);

   memset(&in, 0, sizeof(in));
   in.FrameArguments[in.NumFrameArguments].Type = D3D12_VIDEO_DECODE_ARGUMENT_TYPE_PICTURE_PARAMETERS;
   in.FrameArguments[in.NumFrameArguments].Size = f->pic_bytes;
   in.FrameArguments[in.NumFrameArguments].pData = (void *)f->pic;
   in.NumFrameArguments++;
   if (f->slices != NULL) {
      in.FrameArguments[in.NumFrameArguments].Type = D3D12_VIDEO_DECODE_ARGUMENT_TYPE_SLICE_CONTROL;
      in.FrameArguments[in.NumFrameArguments].Size = f->slice_bytes;
      in.FrameArguments[in.NumFrameArguments].pData = (void *)f->slices;
      in.NumFrameArguments++;
   }
   if (f->qm != NULL) {
      in.FrameArguments[in.NumFrameArguments].Type = D3D12_VIDEO_DECODE_ARGUMENT_TYPE_INVERSE_QUANTIZATION_MATRIX;
      in.FrameArguments[in.NumFrameArguments].Size = f->qm_bytes;
      in.FrameArguments[in.NumFrameArguments].pData = (void *)f->qm;
      in.NumFrameArguments++;
   }
   in.ReferenceFrames.NumTexture2Ds = d->layers;
   in.ReferenceFrames.ppTexture2Ds = d->ref_tex;
   in.ReferenceFrames.pSubresources = d->ref_sub;
   in.ReferenceFrames.ppHeaps = d->ref_heap;
   in.CompressedBitstream.pBuffer = d->stream;
   in.CompressedBitstream.Offset = f->offset;
   in.CompressedBitstream.Size = f->stream_bytes;
   in.pHeap = d->heap;
   memset(&out, 0, sizeof(out));
   out.pOutputTexture2D = out_tex;
   out.OutputSubresource = out_sub;
   if (conv_on)
      out.ConversionArguments = *conv;
   if (hg != NULL)
      for (unsigned i = 0; i < 4u; i++)
         out.Histograms[i] = hg[i];
   l1->lpVtbl->DecodeFrame1(l1, d->dec, &out, &in);

   for (unsigned i = 0; i < nb; i++) {
      const D3D12_RESOURCE_STATES s = b[i].Transition.StateBefore;

      b[i].Transition.StateBefore = b[i].Transition.StateAfter;
      b[i].Transition.StateAfter = s;
   }
   d->dq.dec->lpVtbl->ResourceBarrier(d->dq.dec, nb, b);
}

/* ---- vhist_h264 与 vhist_hevc10：直方图的逐帧比较 ------------------------------ */

/* 一项的累计 */
typedef struct D12V_HIST_SEG {
   const char *name;
   uint32_t mask;      /* 参与比较的分量位（能力回答与 YUV 的交） */
   unsigned frames;    /* 提交的帧数 */
   unsigned compared;  /* 比过的帧数 */
   unsigned pass;      /* 各分量都逐箱相等的帧数 */
   int bad;            /* 有一帧不等 */
   char first[200];    /* 第一处不符 */
} D12V_HIST_SEG;

/* 一段的解码会话与状态 */
typedef struct D12V_HIST_RUN {
   D12V_CTX *c;
   D12V_DEC d;
   ID3D12VideoDecodeCommandList1 *l1;
   ID3D12Resource *hb;                                  /* 直方图缓冲 */
   uint8_t *native;                                     /* 原生输出一层的读回 */
   uint32_t gpu[D12V_HIST_COMPONENTS * D12V_HIST_BINS]; /* 直方图缓冲的读回 */
   D12V_HIST_SEG s;
} D12V_HIST_RUN;

static const char *
d12v_hist_comp_name(uint32_t comp)
{
   return comp == 2u ? "v" : comp == 1u ? "u" : "y";
}

/* 读回一层与直方图缓冲，在 CPU 上重算直方图并逐箱比。 */
static void
d12v_hist_compare(D12V_HIST_RUN *r, uint32_t frame, uint32_t layer)
{
   D12V_CTX *c = r->c;
   D12V_DEC *d = &r->d;
   const uint32_t bytes = d->fmt == DXGI_FORMAT_P010 ? 2u : 1u;
   const uint32_t shift = bytes == 2u ? 8u : 0u;
   const uint8_t *uv = d12v_dec_uv(d, r->native);
   uint32_t sums[D12V_HIST_COMPONENTS] = { 0u, 0u, 0u };
   uint32_t mismatches = 0;
   uint32_t want[D12V_HIST_BINS];

   for (uint32_t comp = 0; comp < D12V_HIST_COMPONENTS; comp++) {
      const uint32_t *gpu = &r->gpu[comp * D12V_HIST_BINS];

      if ((r->s.mask & (1u << comp)) == 0u)
         continue;
      if (comp == 0u)
         d12v_hist_cpu(r->native, (size_t)d->lay.row_bytes[0], d->width, d->height, bytes, bytes, shift, want);
      else
         d12v_hist_cpu(uv + (comp == 2u ? bytes : 0u), (size_t)d->lay.row_bytes[1], d->width / 2u, d->height / 2u,
                       bytes, 2u * bytes, shift, want);
      for (uint32_t bin = 0; bin < D12V_HIST_BINS; bin++) {
         sums[comp] += gpu[bin];
         if (want[bin] != gpu[bin]) {
            mismatches++;
            if (r->s.first[0] == '\0')
               snprintf(r->s.first, sizeof(r->s.first), "frame=%u layer=%u component=%s bin=%u got=%u want=%u", frame,
                        layer, d12v_hist_comp_name(comp), bin, gpu[bin], want[bin]);
         }
      }
   }
   r->s.compared++;
   if (mismatches == 0)
      r->s.pass++;
   else
      r->s.bad = 1;
   d12v_line(c, "frame=%u layer=%u mask=0x%x totals=%u,%u,%u mismatched_bins=%u first=%s", frame, layer, r->s.mask,
             sums[0], sums[1], sums[2], mismatches, r->s.first[0] != '\0' ? r->s.first : "none");
}

/* 解一帧并比直方图：码流、解码列表、DecodeFrame1（带直方图）、读回。返回 1 = 继续。 */
static int
d12v_hist_frame(D12V_HIST_RUN *r, const D12V_DEC_FRAME *f)
{
   D3D12_VIDEO_DECODE_OUTPUT_HISTOGRAM hg[4];

   memset(hg, 0, sizeof(hg));
   for (uint32_t i = 0; i < D12V_HIST_COMPONENTS; i++)
      if ((r->s.mask & (1u << i)) != 0u) {
         hg[i].Offset = (UINT64)i * D12V_HIST_COMPONENT_BYTES;
         hg[i].pBuffer = r->hb;
      }
   if (FAILED(d12v_dec_stage(&r->d, f->stream, f->stream_bytes, f->offset)) || FAILED(d12v_dec_begin(&r->d)))
      return 0;
   d12v_hist_record(&r->d, r->l1, f, r->d.tex.res, d12v_pure_subresource(0, f->layer, 0, 1, r->d.layers), NULL, hg);
   if (FAILED(d12v_dec_end(&r->d)))
      return 0;
   r->s.frames++;
   if (FAILED(d12v_dec_read(&r->d, f->layer, r->native)) || FAILED(d12v_hist_read(&r->d, r->hb, r->gpu)))
      return 0;
   d12v_hist_compare(r, r->s.frames - 1u, f->layer);
   return 1;
}

/* 一段结束：打一行明细，把直方图的不符按本驱动的取值判。built 是探针自己没建成
 * 或请求失败时的一步（不是 NULL 时这一项停在这里）。 */
static void
d12v_hist_seg_end(D12V_CTX *c, D12V_DEC *d, const D12V_HIST_SEG *s, const char *built)
{
   d12v_line(c, "segment=%s size=%ux%u format=%s frames=%u compared=%u pass=%u mask=0x%x first_mismatch=%s%s%s",
             s->name, d->width, d->height, d12v_pure_format_name(d->fmt), s->frames, s->compared, s->pass, s->mask,
             s->first[0] != '\0' ? s->first : "none", built != NULL ? " broken=" : "", built != NULL ? built : "");
   if (built != NULL) {
      d12v_fail(c, "segment=%s %s", s->name, built);
      return;
   }
   if (d->step != NULL) {
      d12v_line(c, "segment=%s step=%s hr=0x%08lx", s->name, d->step, (unsigned long)d->hr);
      d12v_reject(c, d->step, d->hr);
      return;
   }
   if (s->bad)
      d12v_own(c, 0, "segment=%s pass=%u/%u first %s", s->name, s->pass, s->compared, s->first);
}

/* 填一帧的 H.264 参数（与 d12v_h264_visit 相同）。 */
static void
d12v_hist_h264_frame(D12V_DEC_FRAME *f, const D12V_H264_PIC *p)
{
   memset(f, 0, sizeof(*f));
   f->pic = &p->pic;
   f->pic_bytes = (UINT)sizeof(p->pic);
   f->qm = &p->qm;
   f->qm_bytes = (UINT)sizeof(p->qm);
   f->slices = p->slices;
   f->slice_bytes = (UINT)(p->slice_count * sizeof(DXVA_Slice_H264_Short));
   f->stream = p->data;
   f->stream_bytes = p->bytes;
   f->layer = p->layer;
}

/* H.264 一段的逐帧回调：解一帧并比直方图。返回 1 = 继续。 */
static int
d12v_hist_h264_visit(void *ctx, const D12V_H264_PIC *p)
{
   D12V_HIST_RUN *r = (D12V_HIST_RUN *)ctx;
   D12V_DEC_FRAME f;

   d12v_hist_h264_frame(&f, p);
   return d12v_hist_frame(r, &f);
}

/* vhist_h264：第一段 H.264（baseline 320×240）每帧 Y、U、V 三个分量的直方图。 */
static void
d12v_hist_h264(D12V_CTX *c)
{
   const VDV_SEGMENT *seg = &k_vdv_segments[0];
   D12V_HIST_RUN r;
   D12V_VDEC_ITEM it;
   UINT comps = 0, bins = 0, bits = 0;
   char why[200];
   HRESULT hr;
   int rc;

   memset(&it, 0, sizeof(it));
   it.c = c;
   if (!d12v_vdec_start(c, &D3D12_VIDEO_DECODE_PROFILE_H264, D12V_EXP_H264))
      return;
   hr = d12v_hist_query(c, &D3D12_VIDEO_DECODE_PROFILE_H264, "H264", DXGI_FORMAT_NV12, seg->Width, seg->Height, &comps,
                        &bins, &bits);
   if (FAILED(hr) && !d12v_pure_hr_unsupported(hr)) {
      d12v_fail(c, "DECODE_HISTOGRAM profile=H264 hr=0x%08lx", (unsigned long)hr);
      return;
   }
   if ((comps & D12V_HIST_MASK_YUV) == 0u) {
      if (c->own)
         d12v_fail(c, "DECODE_HISTOGRAM profile=H264 components=0x0 want bit 0x7");
      else
         d12v_skip(c, "reason=hist_not_reported profile=H264 components=0x%x", comps);
      return;
   }
   if (bins != D12V_HIST_BINS) {
      d12v_own(c, 0, "DECODE_HISTOGRAM profile=H264 bins=%u want=%u (the probe reads 256 bins)", bins, D12V_HIST_BINS);
      return;
   }

   memset(&r, 0, sizeof(r));
   r.c = c;
   r.s.name = seg->Name;
   r.s.mask = comps & D12V_HIST_MASK_YUV;
   rc = d12v_dec_open(c, &D3D12_VIDEO_DECODE_PROFILE_H264, DXGI_FORMAT_NV12, seg->Width, seg->Height,
                      D12V_DEC_LAYERS_AVC, seg->Bytes + 16u, &r.d);
   if (d12v_vdec_opened(&it, &r.d, rc, seg->Name)) {
      why[0] = '\0';
      r.l1 = d12v_hist_list1(&r.d);
      if (r.l1 != NULL && SUCCEEDED(d12v_hist_buffer(&r.d, &r.hb))) {
         r.native = (uint8_t *)malloc((size_t)r.d.lay.packed_bytes);
         if (r.native == NULL)
            snprintf(why, sizeof(why), "out of memory for the %llu-byte readback",
                     (unsigned long long)r.d.lay.packed_bytes);
         else if (!d12v_h264_walk(seg->Data, seg->Bytes, r.d.layers, d12v_hist_h264_visit, &r, why, sizeof(why)) &&
                  why[0] == '\0')
            snprintf(why, sizeof(why), "the stream walk stopped");
      }
      d12v_hist_seg_end(c, &r.d, &r.s, why[0] != '\0' ? why : NULL);
      free(r.native);
      if (r.hb != NULL)
         r.hb->lpVtbl->Release(r.hb);
      if (r.l1 != NULL)
         r.l1->lpVtbl->Release(r.l1);
   }
   d12v_dec_close(&r.d);
}

/* vhist_hevc10：HEVC Main10 一段（P010）每帧 Y、U、V 三个分量的直方图。 */
static void
d12v_hist_hevc10(D12V_CTX *c)
{
   const VDVH_SEGMENT *seg = NULL;
   D12V_HIST_RUN r;
   D12V_VDEC_ITEM it;
   UINT comps = 0, bins = 0, bits = 0;
   size_t cap = 0;
   char why[200];
   HRESULT hr;
   int rc;

   memset(&it, 0, sizeof(it));
   it.c = c;
   if (!d12v_vdec_start(c, &D3D12_VIDEO_DECODE_PROFILE_HEVC_MAIN10, D12V_EXP_HEVC))
      return;
   for (unsigned i = 0; i < VDVH_SEGMENT_COUNT; i++)
      if (k_vdvh_segments[i].BitDepth >= 10u) {
         seg = &k_vdvh_segments[i];
         break;
      }
   if (seg == NULL) {
      d12v_fail(c, "the HEVC vector header has no 10-bit segment");
      return;
   }
   hr = d12v_hist_query(c, &D3D12_VIDEO_DECODE_PROFILE_HEVC_MAIN10, "HEVC10", DXGI_FORMAT_P010, seg->CodedWidth,
                        seg->CodedHeight, &comps, &bins, &bits);
   if (FAILED(hr) && !d12v_pure_hr_unsupported(hr)) {
      d12v_fail(c, "DECODE_HISTOGRAM profile=HEVC10 hr=0x%08lx", (unsigned long)hr);
      return;
   }
   if ((comps & D12V_HIST_MASK_YUV) == 0u) {
      if (c->own)
         d12v_fail(c, "DECODE_HISTOGRAM profile=HEVC10 components=0x0 want bit 0x7");
      else
         d12v_skip(c, "reason=hist_not_reported profile=HEVC10 components=0x%x", comps);
      return;
   }
   if (bins != D12V_HIST_BINS) {
      d12v_own(c, 0, "DECODE_HISTOGRAM profile=HEVC10 bins=%u want=%u (the probe reads 256 bins)", bins, D12V_HIST_BINS);
      return;
   }
   for (uint32_t i = 0; i < seg->FrameCount; i++)
      if (seg->Frames[i].Bytes > cap)
         cap = seg->Frames[i].Bytes;

   memset(&r, 0, sizeof(r));
   r.c = c;
   r.s.name = seg->Name;
   r.s.mask = comps & D12V_HIST_MASK_YUV;
   rc = d12v_dec_open(c, &D3D12_VIDEO_DECODE_PROFILE_HEVC_MAIN10, DXGI_FORMAT_P010, seg->CodedWidth, seg->CodedHeight,
                      D12V_DEC_LAYERS_AVC, cap + 16u, &r.d);
   if (d12v_vdec_opened(&it, &r.d, rc, seg->Name)) {
      const char *broken = NULL;
      char bb[200];

      why[0] = '\0';
      r.l1 = d12v_hist_list1(&r.d);
      if (r.l1 != NULL && SUCCEEDED(d12v_hist_buffer(&r.d, &r.hb))) {
         r.native = (uint8_t *)malloc((size_t)r.d.lay.packed_bytes);
         if (r.native == NULL)
            broken = "out of memory for the readback";
      }
      for (uint32_t i = 0; r.l1 != NULL && r.hb != NULL && r.native != NULL && broken == NULL && i < seg->FrameCount;
           i++) {
         const VDVH_FRAME *vf = &seg->Frames[i];
         DXVA_PicParams_HEVC pic;
         DXVA_Qmatrix_HEVC qm;
         D12V_DEC_FRAME f;

         /* 向量头按 sizeof 存结构的字节（结构含位域），原样重组 */
         memcpy(&pic, vf->PicParams, sizeof(pic));
         memset(&f, 0, sizeof(f));
         f.pic = &pic;
         f.pic_bytes = (UINT)sizeof(pic);
         if (vf->Qmatrix != NULL) {
            memcpy(&qm, vf->Qmatrix, sizeof(qm));
            f.qm = &qm;
            f.qm_bytes = (UINT)sizeof(qm);
         }
         f.slices = vf->Slices;
         f.slice_bytes = (UINT)(vf->SliceCount * sizeof(DXVA_Slice_HEVC_Short));
         f.stream = vf->Data;
         f.stream_bytes = (UINT)vf->Bytes;
         f.layer = pic.CurrPic.Index7Bits;
         if (f.layer >= r.d.layers) {
            snprintf(bb, sizeof(bb), "frame %u: CurrPic.Index7Bits %u is outside the %u layers", i, f.layer,
                     r.d.layers);
            broken = bb;
            break;
         }
         if (!d12v_hist_frame(&r, &f))
            break;
      }
      d12v_hist_seg_end(c, &r.d, &r.s, broken);
      free(r.native);
      if (r.hb != NULL)
         r.hb->lpVtbl->Release(r.hb);
      if (r.l1 != NULL)
         r.l1->lpVtbl->Release(r.l1);
   }
   d12v_dec_close(&r.d);
}

/* ---- vhist_conv：解码时转换 ------------------------------------------------------ */

/* 一项的累计与工作缓冲 */
typedef struct D12V_HIST_CONV {
   D12V_CTX *c;
   D12V_DEC d;
   ID3D12VideoDecodeCommandList1 *l1;
   D12V_TEX out;       /* 转换输出（宽高各一半的 NV12，一层） */
   D12V_LAYOUT olay;   /* 输出一层的读回布局 */
   uint8_t *native;    /* 原生输出（参考纹理那一层）的读回 */
   uint8_t *obuf;      /* 转换输出的读回 */
   unsigned frames;    /* 提交的帧数 */
   unsigned compared;  /* 比过的次数 */
   unsigned pass;      /* 在容差之内的次数 */
   unsigned y_max;     /* 所有比较里亮度最大差的最大值 */
   double y_mean;      /* 所有比较里亮度平均差的最大值 */
   double uv_mean;     /* 所有比较里色度平均差的最大值 */
   int bad;            /* 有一次超差 */
   char first[240];    /* 第一处超差 */
} D12V_HIST_CONV;

/* 比一次转换输出：亮度按原生输出的 2×2 平均（四舍五入），色度按原生色度的
 * 2×2 平均（四舍五入），只比可见区。本项两侧都是 NV12，样本按 8 位读。 */
static void
d12v_hist_conv_compare(D12V_HIST_CONV *cv, uint32_t frame)
{
   D12V_CTX *c = cv->c;
   D12V_DEC *d = &cv->d;
   const uint32_t ow = d->width / 2u;
   const uint32_t oh = d->height / 2u;
   const uint32_t ocw = ow / 2u;
   const uint32_t och = oh / 2u;
   const size_t nYp = (size_t)d->lay.row_bytes[0];
   const uint8_t *nUV = d12v_dec_uv(d, cv->native);
   const size_t nUp = (size_t)d->lay.row_bytes[1];
   const size_t oYp = (size_t)cv->olay.row_bytes[0];
   const uint8_t *oUV = cv->obuf + (size_t)cv->olay.rows[0] * (size_t)cv->olay.row_bytes[0];
   const size_t oUp = (size_t)cv->olay.row_bytes[1];
   uint32_t ymax = 0;
   uint64_t ysum = 0, usum = 0, vsum = 0;
   double ymean, umean, vmean;
   int ok;

   for (uint32_t y = 0; y < oh; y++)
      for (uint32_t x = 0; x < ow; x++) {
         const size_t r0 = (size_t)(2u * y) * nYp;
         const size_t r1 = (size_t)(2u * y + 1u) * nYp;
         const uint32_t s = (uint32_t)cv->native[r0 + 2u * x] + cv->native[r0 + 2u * x + 1u] +
                            cv->native[r1 + 2u * x] + cv->native[r1 + 2u * x + 1u];
         const uint32_t want = (s + 2u) / 4u;
         const uint32_t got = cv->obuf[(size_t)y * oYp + x];
         const uint32_t diff = got > want ? got - want : want - got;

         if (diff > ymax)
            ymax = diff;
         ysum += diff;
      }
   for (uint32_t y = 0; y < och; y++)
      for (uint32_t x = 0; x < ocw; x++) {
         const uint8_t *p = nUV + (size_t)(2u * y) * nUp + (size_t)(2u * x) * 2u;
         const uint8_t *o = oUV + (size_t)y * oUp + (size_t)x * 2u;
         const uint32_t su = (uint32_t)p[0] + p[2] + p[nUp] + p[nUp + 2];
         const uint32_t sv = (uint32_t)p[1] + p[3] + p[nUp + 1] + p[nUp + 3];
         const uint32_t wu = (su + 2u) / 4u;
         const uint32_t wv = (sv + 2u) / 4u;
         const uint32_t gu = o[0];
         const uint32_t gv = o[1];

         usum += gu > wu ? gu - wu : wu - gu;
         vsum += gv > wv ? gv - wv : wv - gv;
      }
   ymean = (double)ysum / (double)(ow * oh);
   umean = (double)usum / (double)(ocw * och);
   vmean = (double)vsum / (double)(ocw * och);
   ok = ymax <= D12V_HIST_CONV_Y_MAX && ymean <= D12V_HIST_CONV_Y_MEAN && umean <= D12V_HIST_CONV_UV_MEAN &&
        vmean <= D12V_HIST_CONV_UV_MEAN;
   cv->compared++;
   if (ok) {
      cv->pass++;
   } else {
      cv->bad = 1;
      if (cv->first[0] == '\0')
         snprintf(cv->first, sizeof(cv->first), "frame=%u y_max=%u y_mean=%.2f u_mean=%.2f v_mean=%.2f", frame, ymax,
                  ymean, umean, vmean);
   }
   if (ymax > cv->y_max)
      cv->y_max = ymax;
   if (ymean > cv->y_mean)
      cv->y_mean = ymean;
   if (umean > cv->uv_mean)
      cv->uv_mean = umean;
   if (vmean > cv->uv_mean)
      cv->uv_mean = vmean;
   d12v_line(c, "frame=%u out=%ux%u y_max=%u y_mean=%.2f u_mean=%.2f v_mean=%.2f tolerance=%u/%.1f/%.1f", frame, ow,
             oh, ymax, ymean, umean, vmean, D12V_HIST_CONV_Y_MAX, D12V_HIST_CONV_Y_MEAN, D12V_HIST_CONV_UV_MEAN);
}

/* 解一帧并比转换输出：开转换、参考纹理是数组里这一帧的那一层、输出到另一张纹理；
 * 读回参考那一层（原生输出）与转换输出。 */
static int
d12v_hist_conv_frame(D12V_HIST_CONV *cv, const D12V_DEC_FRAME *f, uint32_t frame)
{
   D12V_DEC *d = &cv->d;
   D3D12_VIDEO_DECODE_CONVERSION_ARGUMENTS1 conv;

   memset(&conv, 0, sizeof(conv));
   conv.Enable = TRUE;
   conv.pReferenceTexture2D = d->tex.res;
   conv.ReferenceSubresource = d12v_pure_subresource(0, f->layer, 0, 1, d->layers);
   conv.OutputColorSpace = D12V_HIST_CONV_COLOR_SPACE;
   conv.DecodeColorSpace = D12V_HIST_CONV_COLOR_SPACE;
   conv.OutputWidth = d->width / 2u;
   conv.OutputHeight = d->height / 2u;
   if (FAILED(d12v_dec_stage(d, f->stream, f->stream_bytes, f->offset)) || FAILED(d12v_dec_begin(d)))
      return 0;
   d12v_hist_record(d, cv->l1, f, cv->out.res, 0, &conv, NULL);
   if (FAILED(d12v_dec_end(d)))
      return 0;
   cv->frames++;
   if (FAILED(d12v_dec_read(d, f->layer, cv->native)))
      return 0;
   if (FAILED(d12v_tex_readback(d->dev, &d->cq, &cv->out, 0, cv->obuf))) {
      d12v_hist_take_queue(d, "conv_readback");
      return 0;
   }
   d12v_hist_conv_compare(cv, frame);
   return 1;
}

/* H.264 一段的逐帧回调：每帧开转换比一次。返回 1 = 继续。 */
static int
d12v_hist_conv_visit(void *ctx, const D12V_H264_PIC *p)
{
   D12V_HIST_CONV *cv = (D12V_HIST_CONV *)ctx;
   D12V_DEC_FRAME f;

   d12v_hist_h264_frame(&f, p);
   return d12v_hist_conv_frame(cv, &f, p->index);
}

/* vhist_conv：第一段 H.264 每帧开解码转换，输出宽高各一半。 */
static void
d12v_hist_conv(D12V_CTX *c)
{
   const VDV_SEGMENT *seg = &k_vdv_segments[0];
   D3D12_FEATURE_DATA_VIDEO_DECODE_CONVERSION_SUPPORT q;
   D12V_HIST_CONV cv;
   D12V_VDEC_ITEM it;
   const UINT ow = seg->Width / 2u;
   const UINT oh = seg->Height / 2u;
   char why[200];
   HRESULT hr;
   int rc;

   memset(&it, 0, sizeof(it));
   it.c = c;
   if (!d12v_vdec_start(c, &D3D12_VIDEO_DECODE_PROFILE_H264, D12V_EXP_H264))
      return;
   hr = d12v_hist_query_conv(c, &D3D12_VIDEO_DECODE_PROFILE_H264, "H264", DXGI_FORMAT_NV12, seg->Width, seg->Height,
                             DXGI_FORMAT_NV12, ow, oh, &q);
   if (FAILED(hr) && !d12v_pure_hr_unsupported(hr)) {
      d12v_fail(c, "DECODE_CONVERSION_SUPPORT profile=H264 hr=0x%08lx", (unsigned long)hr);
      return;
   }
   if ((q.SupportFlags & D3D12_VIDEO_DECODE_CONVERSION_SUPPORT_FLAG_SUPPORTED) == 0) {
      if (c->own)
         d12v_fail(c, "DECODE_CONVERSION_SUPPORT profile=H264 support=0x%x want bit 0x1", (unsigned)q.SupportFlags);
      else
         d12v_skip(c, "reason=conv_not_reported profile=H264 out=%ux%u", ow, oh);
      return;
   }
   if (q.ScaleSupport.OutputSizeRange.MinWidth > ow || q.ScaleSupport.OutputSizeRange.MinHeight > oh ||
       q.ScaleSupport.OutputSizeRange.MaxWidth < ow || q.ScaleSupport.OutputSizeRange.MaxHeight < oh) {
      d12v_own(c, 0, "DECODE_CONVERSION_SUPPORT out=%ux%u outside range=%ux%u..%ux%u", ow, oh,
               q.ScaleSupport.OutputSizeRange.MinWidth, q.ScaleSupport.OutputSizeRange.MinHeight,
               q.ScaleSupport.OutputSizeRange.MaxWidth, q.ScaleSupport.OutputSizeRange.MaxHeight);
      return;
   }

   memset(&cv, 0, sizeof(cv));
   cv.c = c;
   rc = d12v_dec_open(c, &D3D12_VIDEO_DECODE_PROFILE_H264, DXGI_FORMAT_NV12, seg->Width, seg->Height,
                      D12V_DEC_LAYERS_AVC, seg->Bytes + 16u, &cv.d);
   if (d12v_vdec_opened(&it, &cv.d, rc, seg->Name)) {
      why[0] = '\0';
      cv.l1 = d12v_hist_list1(&cv.d);
      if (cv.l1 != NULL) {
         hr = d12v_tex_create(c->dev, DXGI_FORMAT_NV12, ow, oh, 1, D3D12_RESOURCE_FLAG_NONE, &cv.out);
         if (FAILED(hr))
            d12v_dec_step(&cv.d, "create_output_texture", hr);
      }
      if (cv.l1 != NULL && cv.out.res != NULL) {
         d12v_tex_layout(c->dev, &cv.out, 0, &cv.olay);
         cv.native = (uint8_t *)malloc((size_t)cv.d.lay.packed_bytes);
         cv.obuf = (uint8_t *)malloc((size_t)cv.olay.packed_bytes);
         if (cv.native == NULL || cv.obuf == NULL)
            snprintf(why, sizeof(why), "out of memory for the readbacks");
         else if (!d12v_h264_walk(seg->Data, seg->Bytes, cv.d.layers, d12v_hist_conv_visit, &cv, why, sizeof(why)) &&
                  why[0] == '\0')
            snprintf(why, sizeof(why), "the stream walk stopped");
      }
      d12v_line(c, "segment=%s size=%ux%u out=%ux%u frames=%u compared=%u pass=%u y_max=%u y_mean=%.2f uv_mean=%.2f "
                   "first_mismatch=%s%s%s",
                seg->Name, cv.d.width, cv.d.height, ow, oh, cv.frames, cv.compared, cv.pass, cv.y_max, cv.y_mean,
                cv.uv_mean, cv.first[0] != '\0' ? cv.first : "none", why[0] != '\0' ? " broken=" : "",
                why[0] != '\0' ? why : "");
      if (why[0] != '\0')
         d12v_fail(c, "segment=%s %s", seg->Name, why);
      else if (cv.d.step != NULL) {
         d12v_line(c, "segment=%s step=%s hr=0x%08lx", seg->Name, cv.d.step, (unsigned long)cv.d.hr);
         d12v_reject(c, cv.d.step, cv.d.hr);
      } else if (cv.bad) {
         d12v_own(c, 0, "segment=%s pass=%u/%u first %s", seg->Name, cv.pass, cv.compared, cv.first);
      } else if (cv.compared == 0) {
         d12v_fail(c, "segment=%s no frame was compared", seg->Name);
      }
      free(cv.native);
      free(cv.obuf);
      d12v_tex_release(&cv.out);
      if (cv.l1 != NULL)
         cv.l1->lpVtbl->Release(cv.l1);
   }
   d12v_dec_close(&cv.d);
}

static const D12V_SUBTEST d12v_vhist_tests[] = {
   { "vhist_caps", d12v_hist_caps },
   { "vhist_h264", d12v_hist_h264 },
   { "vhist_hevc10", d12v_hist_hevc10 },
   { "vhist_conv", d12v_hist_conv },
};

static const D12V_GROUP d12v_vhist_group = {
   "-vhist",
   d12v_vhist_tests,
   (unsigned)(sizeof(d12v_vhist_tests) / sizeof(d12v_vhist_tests[0])),
};

#endif /* D3D12PROBE_VHIST_H */
