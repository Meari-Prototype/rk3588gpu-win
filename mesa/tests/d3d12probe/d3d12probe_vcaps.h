/*
 * d3d12probe_vcaps.h —— -vcaps：D3D12 视频能力（模块文档 docs\video\testing\d3d12probe-video\）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：VID-TEST-D12V
 *
 * 本文件是 d3d12probe.c 的一部分，在 d3d12probe_video.h 之后被包含，不单独编译。
 * 只调 ID3D12VideoDevice::CheckFeatureSupport 与 QueryInterface，另建一张视频编码命令列表；
 * 不建解码器、处理器与编码器，不提交任何工作，不建窗口。
 *
 * 能力号用 API 的 D3D12_FEATURE_VIDEO_*（SDK um\d3d12video.h），明细行写 API 的名字。
 * 查询的结构与入参照 mesa d3d12 驱动的写法（mesa-26.0.8\src\gallium\drivers\d3d12\
 * d3d12_video_screen.cpp 的解码与处理能力查询、d3d12_video_proc.cpp 的处理器建立）。
 *
 * 子测试（判定的两层见 d3d12probe_video.h 文件头）：
 *   vcaps_device   QI ID3D12VideoDevice、1、2、3 与 ID3D12VideoDevice4；编码区域支持时
 *                  建一张视频编码命令列表（ID3D12VideoEncodeCommandList2）并 QI 4。
 *   vcaps_area     FEATURE_AREA_SUPPORT（NodeIndex 0）。
 *   vcaps_decode   解码 profile、各 profile 的输出格式、DECODE_SUPPORT、DECODER_HEAP_SIZE1、
 *                  DECODE_CONVERSION_SUPPORT 与 DECODE_HISTOGRAM。
 *   vcaps_process  PROCESS_SUPPORT 六组、PROCESS_MAX_INPUT_STREAMS、PROCESS_REFERENCE_INFO、
 *                  PROCESSOR_SIZE1。
 *   vcaps_misc     MOTION_ESTIMATOR、EXTENSION_COMMAND_COUNT、DECODE_PROTECTED_RESOURCES、
 *                  PROCESS_PROTECTED_RESOURCES、ARCHITECTURE。
 *   vcaps_encode_h264  H.264 MAIN 与 HIGH 各按 mesa 的编码能力查询次序查一条序列（见"编码"一节）。
 *   vcaps_encode_hevc  HEVC MAIN 同上，配置组本驱动的一组在前、mesa 的六组在后。
 *   vcaps_repeat   上面三条序列各连查 35 次，全部出参与第一次逐字节相同。
 */
#ifndef D3D12PROBE_VCAPS_H
#define D3D12PROBE_VCAPS_H

/* 一次能力查询 */
static HRESULT
d12v_caps(D12V_CTX *c, D3D12_FEATURE_VIDEO f, void *data, size_t size)
{
   return c->vdev->lpVtbl->CheckFeatureSupport(c->vdev, f, data, (UINT)size);
}

/* GUID 的名字；认不出时写原文 */
static const char *
d12v_guid_text(const GUID *g, char *buf, size_t n)
{
   const char *name = d12v_pure_profile_name(g);

   if (name != NULL)
      return name;
   snprintf(buf, n, "{%08lx-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x}", (unsigned long)g->Data1, g->Data2,
            g->Data3, g->Data4[0], g->Data4[1], g->Data4[2], g->Data4[3], g->Data4[4], g->Data4[5], g->Data4[6],
            g->Data4[7]);
   return buf;
}

/* 格式的名字；认不出时写格式号 */
static const char *
d12v_format_text(DXGI_FORMAT f, char *buf, size_t n)
{
   const char *name = d12v_pure_format_name(f);

   if (name != NULL)
      return name;
   snprintf(buf, n, "fmt%u", (unsigned)f);
   return buf;
}

/* ---- vcaps_device ----------------------------------------------------------- */

static HRESULT
d12v_qi_print(IUnknown *obj, const IID *iid)
{
   IUnknown *p = NULL;
   const HRESULT hr = obj->lpVtbl->QueryInterface(obj, iid, (void **)&p);

   if (SUCCEEDED(hr) && p != NULL)
      p->lpVtbl->Release(p);
   return hr;
}

static void
d12v_vcaps_device(D12V_CTX *c)
{
   IUnknown *dev = (IUnknown *)c->dev;
   const HRESULT hr0 = d12v_qi_print(dev, &IID_ID3D12VideoDevice);
   const HRESULT hr1 = d12v_qi_print(dev, &IID_ID3D12VideoDevice1);
   const HRESULT hr2 = d12v_qi_print(dev, &IID_ID3D12VideoDevice2);
   const HRESULT hr3 = d12v_qi_print(dev, &IID_ID3D12VideoDevice3);
   const HRESULT hr4 = d12v_qi_print(dev, &d12v_iid_video_device4);

   d12v_line(c, "fl=%s qi_video_device=0x%08lx qi_video_device1=0x%08lx qi_video_device2=0x%08lx "
                "qi_video_device3=0x%08lx qi_video_device4=0x%08lx",
             c->fl, (unsigned long)hr0, (unsigned long)hr1, (unsigned long)hr2, (unsigned long)hr3,
             (unsigned long)hr4);
   if (FAILED(hr0))
      d12v_fail(c, "qi_video_device hr=0x%08lx", (unsigned long)hr0);
   /* mesa d3d12 驱动的编码能力查询要 ID3D12VideoDevice3 */
   d12v_own(c, SUCCEEDED(hr1), "qi_video_device1=0x%08lx", (unsigned long)hr1);
   d12v_own(c, SUCCEEDED(hr2), "qi_video_device2=0x%08lx", (unsigned long)hr2);
   d12v_own(c, SUCCEEDED(hr3), "qi_video_device3=0x%08lx", (unsigned long)hr3);

   /* 编码命令列表：mesa 经 ID3D12Device4::CreateCommandList1 建 ID3D12VideoEncodeCommandList2，
    * 再 QI 4（有 4 时走 EncodeFrame1）。只在编码区域支持时建；4 的 QI 只打印。 */
   if (!c->area.VideoEncodeSupport) {
      d12v_line(c, "encode_list skipped area_encode=0");
      return;
   }
   {
      D12V_QUEUE q;
      const HRESULT hr = d12v_queue_open(c->dev, D3D12_COMMAND_LIST_TYPE_VIDEO_ENCODE, &q);
      HRESULT hr_l4 = E_FAIL;

      if (SUCCEEDED(hr))
         hr_l4 = d12v_qi_print((IUnknown *)q.enc, &d12v_iid_encode_list4);
      d12v_line(c, "encode_list hr=0x%08lx step=%s qi_encode_list2=0x%08lx qi_encode_list4=0x%08lx",
                (unsigned long)hr, q.step != NULL ? q.step : "-", (unsigned long)(q.enc != NULL ? S_OK : hr),
                (unsigned long)hr_l4);
      if (FAILED(hr))
         d12v_reject(c, q.step, hr);
      d12v_queue_close(&q);
   }
}

/* ---- vcaps_area ------------------------------------------------------------- */

static void
d12v_vcaps_area(D12V_CTX *c)
{
   D3D12_FEATURE_DATA_VIDEO_FEATURE_AREA_SUPPORT a;
   HRESULT hr;
   const int e264 = g_vexpect[D12V_EXP_H264E], e265 = g_vexpect[D12V_EXP_HEVCE];

   memset(&a, 0, sizeof(a));
   a.NodeIndex = 0;
   hr = d12v_caps(c, D3D12_FEATURE_VIDEO_FEATURE_AREA_SUPPORT, &a, sizeof(a));
   d12v_line(c, "FEATURE_AREA_SUPPORT hr=0x%08lx decode=%d process=%d encode=%d", (unsigned long)hr,
             a.VideoDecodeSupport ? 1 : 0, a.VideoProcessSupport ? 1 : 0, a.VideoEncodeSupport ? 1 : 0);
   if (FAILED(hr)) {
      d12v_fail(c, "FEATURE_AREA_SUPPORT hr=0x%08lx", (unsigned long)hr);
      return;
   }
   d12v_own(c, a.VideoDecodeSupport != 0, "decode=%d want=1", a.VideoDecodeSupport ? 1 : 0);
   /* 编码一类：任一编码开关为 on 时须为真；两个都给了 off 时须为假；其余情况不判 */
   if (e264 == 1 || e265 == 1)
      d12v_own(c, a.VideoEncodeSupport != 0, "encode=0 want=1 (-expect-h264e %s -expect-hevce %s)",
               d12v_expect_text(e264), d12v_expect_text(e265));
   else if (e264 == 0 && e265 == 0)
      d12v_own(c, a.VideoEncodeSupport == 0, "encode=1 want=0 (-expect-h264e off -expect-hevce off)");
}

/* ---- vcaps_decode ----------------------------------------------------------- */

#define D12V_MAX_PROFILES 64
#define D12V_MAX_FORMATS 16

/* 查一个 (profile, 格式, 尺寸) 的 DECODE_SUPPORT，打印一行并判。本驱动的取值只在计划内的
 * 一对上核（planned 为 1）：计划外的一对在本驱动上另记为"计划外"，别家显卡上逐对写出无意义。 */
static void
d12v_decode_support(D12V_CTX *c, const D3D12_VIDEO_DECODE_CONFIGURATION *cfg, const char *pname, DXGI_FORMAT fmt,
                    UINT w, UINT h, int planned)
{
   D3D12_FEATURE_DATA_VIDEO_DECODE_SUPPORT s;
   char fb[16];
   HRESULT hr;

   memset(&s, 0, sizeof(s));
   s.NodeIndex = 0;
   s.Configuration = *cfg;
   s.Width = w;
   s.Height = h;
   s.DecodeFormat = fmt;
   s.FrameRate.Numerator = 30;
   s.FrameRate.Denominator = 1;
   s.BitRate = 0;
   hr = d12v_caps(c, D3D12_FEATURE_VIDEO_DECODE_SUPPORT, &s, sizeof(s));
   d12v_line(c, "DECODE_SUPPORT profile=%s format=%s size=%ux%u hr=0x%08lx support=0x%x config=0x%x tier=%u", pname,
             d12v_format_text(fmt, fb, sizeof(fb)), w, h, (unsigned long)hr, (unsigned)s.SupportFlags,
             (unsigned)s.ConfigurationFlags, (unsigned)s.DecodeTier);
   if (FAILED(hr) || !(s.SupportFlags & D3D12_VIDEO_DECODE_SUPPORT_FLAG_SUPPORTED) ||
       s.DecodeTier == D3D12_VIDEO_DECODE_TIER_NOT_SUPPORTED) {
      d12v_fail(c, "DECODE_SUPPORT profile=%s format=%s size=%ux%u hr=0x%08lx support=0x%x tier=%u", pname,
                d12v_format_text(fmt, fb, sizeof(fb)), w, h, (unsigned long)hr, (unsigned)s.SupportFlags,
                (unsigned)s.DecodeTier);
      return;
   }
   if (!planned)
      return;
   d12v_own(c, s.DecodeTier == D3D12_VIDEO_DECODE_TIER_1, "%s/%s@%ux%u tier=%u want=1", pname,
            d12v_format_text(fmt, fb, sizeof(fb)), w, h, (unsigned)s.DecodeTier);
   d12v_own(c, !(s.ConfigurationFlags & D3D12_VIDEO_DECODE_CONFIGURATION_FLAG_REFERENCE_ONLY_ALLOCATIONS_REQUIRED),
            "%s/%s@%ux%u config=0x%x has REFERENCE_ONLY_ALLOCATIONS_REQUIRED", pname,
            d12v_format_text(fmt, fb, sizeof(fb)), w, h, (unsigned)s.ConfigurationFlags);
}

/* DECODER_HEAP_SIZE1：1920×1080、MaxDecodePictureBufferCount 17；planned 同 d12v_decode_support */
static void
d12v_decode_heap(D12V_CTX *c, const D3D12_VIDEO_DECODE_CONFIGURATION *cfg, const char *pname, DXGI_FORMAT fmt,
                 int planned)
{
   D3D12_FEATURE_DATA_VIDEO_DECODER_HEAP_SIZE1 s;
   char fb[16];
   HRESULT hr;

   memset(&s, 0, sizeof(s));
   s.VideoDecoderHeapDesc.NodeMask = 0;
   s.VideoDecoderHeapDesc.Configuration = *cfg;
   s.VideoDecoderHeapDesc.DecodeWidth = 1920;
   s.VideoDecoderHeapDesc.DecodeHeight = 1080;
   s.VideoDecoderHeapDesc.Format = fmt;
   s.VideoDecoderHeapDesc.FrameRate.Numerator = 30;
   s.VideoDecoderHeapDesc.FrameRate.Denominator = 1;
   s.VideoDecoderHeapDesc.BitRate = 0;
   s.VideoDecoderHeapDesc.MaxDecodePictureBufferCount = 17;
   s.Protected = FALSE;
   hr = d12v_caps(c, D3D12_FEATURE_VIDEO_DECODER_HEAP_SIZE1, &s, sizeof(s));
   d12v_line(c, "DECODER_HEAP_SIZE1 profile=%s format=%s size=1920x1080 dpb=17 hr=0x%08lx l0=%llu l1=%llu", pname,
             d12v_format_text(fmt, fb, sizeof(fb)), (unsigned long)hr, (unsigned long long)s.MemoryPoolL0Size,
             (unsigned long long)s.MemoryPoolL1Size);
   if (FAILED(hr)) {
      d12v_fail(c, "DECODER_HEAP_SIZE1 profile=%s format=%s hr=0x%08lx", pname, d12v_format_text(fmt, fb, sizeof(fb)),
                (unsigned long)hr);
      return;
   }
   if (!planned)
      return;
   d12v_own(c, s.MemoryPoolL0Size > 0, "%s/%s heap_l0=0 want>0", pname, d12v_format_text(fmt, fb, sizeof(fb)));
   d12v_own(c, s.MemoryPoolL1Size == 0, "%s/%s heap_l1=%llu want=0", pname, d12v_format_text(fmt, fb, sizeof(fb)),
            (unsigned long long)s.MemoryPoolL1Size);
}

/* 一个 profile：列格式，逐格式查支持与堆大小，记下计划内的报出 */
static void
d12v_decode_profile(D12V_CTX *c, const GUID *profile, D12V_DECODE_SEEN *seen)
{
   D3D12_VIDEO_DECODE_CONFIGURATION cfg;
   D3D12_FEATURE_DATA_VIDEO_DECODE_FORMAT_COUNT fc;
   D3D12_FEATURE_DATA_VIDEO_DECODE_FORMATS fs;
   DXGI_FORMAT fmts[D12V_MAX_FORMATS];
   char gb[48], fb[16], list[160];
   const char *pname = d12v_guid_text(profile, gb, sizeof(gb));
   HRESULT hr;
   size_t used = 0;

   memset(&cfg, 0, sizeof(cfg));
   cfg.DecodeProfile = *profile;
   cfg.BitstreamEncryption = D3D12_BITSTREAM_ENCRYPTION_TYPE_NONE;
   cfg.InterlaceType = D3D12_VIDEO_FRAME_CODED_INTERLACE_TYPE_NONE;
   memset(&fc, 0, sizeof(fc));
   fc.Configuration = cfg;
   hr = d12v_caps(c, D3D12_FEATURE_VIDEO_DECODE_FORMAT_COUNT, &fc, sizeof(fc));
   if (FAILED(hr) || fc.FormatCount == 0) {
      d12v_line(c, "DECODE_FORMAT_COUNT profile=%s hr=0x%08lx count=%u", pname, (unsigned long)hr, fc.FormatCount);
      d12v_fail(c, "DECODE_FORMAT_COUNT profile=%s hr=0x%08lx count=%u", pname, (unsigned long)hr, fc.FormatCount);
      return;
   }
   memset(&fs, 0, sizeof(fs));
   memset(fmts, 0, sizeof(fmts));
   fs.Configuration = cfg;
   fs.FormatCount = fc.FormatCount < D12V_MAX_FORMATS ? fc.FormatCount : D12V_MAX_FORMATS;
   fs.pOutputFormats = fmts;
   hr = d12v_caps(c, D3D12_FEATURE_VIDEO_DECODE_FORMATS, &fs, sizeof(fs));
   list[0] = '\0';
   for (UINT i = 0; i < fs.FormatCount && used + 1 < sizeof(list); i++)
      used += (size_t)snprintf(list + used, sizeof(list) - used, "%s%s", i ? "," : "",
                               d12v_format_text(fmts[i], fb, sizeof(fb)));
   d12v_line(c, "DECODE_FORMATS profile=%s count=%u hr=0x%08lx formats=%s", pname, fc.FormatCount, (unsigned long)hr,
             list);
   if (FAILED(hr)) {
      d12v_fail(c, "DECODE_FORMATS profile=%s hr=0x%08lx", pname, (unsigned long)hr);
      return;
   }
   for (UINT i = 0; i < fs.FormatCount; i++) {
      const int planned = d12v_pure_seen_mark(seen, profile, fmts[i]);

      d12v_decode_support(c, &cfg, pname, fmts[i], 1920, 1080, planned);
      if (d12v_pure_profile_is_av1(profile))
         d12v_decode_support(c, &cfg, pname, fmts[i], 64, 64, planned);
      d12v_decode_heap(c, &cfg, pname, fmts[i], planned);
      if (!planned) {
         char pair[80];

         /* 每一对另打一行：名单装不下而截断时，仍能逐对读出是哪一对 */
         d12v_line(c, "unplanned profile=%s format=%u", pname, (unsigned)fmts[i]);
         snprintf(pair, sizeof(pair), "%s/%s", pname, d12v_format_text(fmts[i], fb, sizeof(fb)));
         d12v_append(seen->unplanned_list, sizeof(seen->unplanned_list), ",", pair);
      }
   }
}

/* 一项"报不支持"的查询（vcaps_decode 与 vcaps_misc 共用）：通用项要求查询给出回答（S_OK，
 * 或表示不支持的错误码），其它失败的 hr 判 FAIL；本驱动要求支持位为 0（或返回表示不支持的
 * 错误码）。 */
static void
d12v_misc_unsupported(D12V_CTX *c, const char *name, HRESULT hr, unsigned bits)
{
   if (FAILED(hr) && !d12v_pure_hr_unsupported(hr))
      d12v_fail(c, "%s hr=0x%08lx", name, (unsigned long)hr);
   d12v_own(c, FAILED(hr) || bits == 0, "%s bits=0x%x want=0", name, bits);
}

/* 解码后处理的能力读数。两项查的都是 H.264，期待跟随本适配器 H.264 解码是否可用：
 *   - 可用时，类 18（解码直方图）对 H.264 1920×1080 NV12 答分量 0x7、256 个分箱、32 位
 *     计数；类 3（解码时转换）对 H.264 NV12 → NV12（两侧 BT.709 有限范围、1920×1080）
 *     答支持、范围 2×2～1920×1080、只收偶数尺寸（0x2）。
 *   - 不可用时（例如关了 VideoEnable 的配置），驱动对没有报出的 profile 答"不支持"：
 *     直方图 Components 为 0（分箱数与位深不判），转换 SupportFlags 不含 SUPPORTED。
 * "可用"与解码计划 H.264/NV12 一行用同一个判定（d12v_plan_expect 与 d12v_pure_expect）：
 * 给了 -expect-h264 时按开关；没给时按这一行报没报。另查一条输出为 B8G8R8A8_UNORM 的
 * 组合：本驱动的解码原生输出只有 NV12 与 P010，这条无论 H.264 是否可用都报不支持。 */
static void
d12v_decode_post_caps(D12V_CTX *c, const D12V_DECODE_SEEN *seen)
{
   D3D12_FEATURE_DATA_VIDEO_DECODE_CONVERSION_SUPPORT cv;
   D3D12_FEATURE_DATA_VIDEO_DECODE_HISTOGRAM hg;
   HRESULT hr;
   const int k264 = d12v_pure_plan_find(&D3D12_VIDEO_DECODE_PROFILE_H264, DXGI_FORMAT_NV12);
   const int e264 = d12v_plan_expect(c, D12V_EXP_H264);
   const int rep264 = k264 >= 0 ? seen->reported[k264] : 0;
   const D12V_JUDGE j264 = d12v_pure_expect(rep264, e264);
   /* PASS 与 FAIL 只在给了开关时出现，按开关；CHECK（报出、没给开关）为可用，
    * SKIP（没报出、没给开关）为不可用 */
   const int h264 =
      (j264 == D12V_JUDGE_PASS || j264 == D12V_JUDGE_FAIL) ? e264 == 1 : j264 == D12V_JUDGE_CHECK;

   d12v_line(c, "DECODE_POST profile=H264 available=%d reported=%d expect=%s", h264, rep264,
             d12v_expect_text(e264));

   /* 类 18：Components 是入参兼出参。先置 Y、U、V 三位，两种读法的实现都能收到
    * 要求；出参按本驱动的回答判。 */
   memset(&hg, 0, sizeof(hg));
   hg.NodeIndex = 0;
   hg.DecodeProfile = D3D12_VIDEO_DECODE_PROFILE_H264;
   hg.Width = 1920;
   hg.Height = 1080;
   hg.DecodeFormat = DXGI_FORMAT_NV12;
   hg.Components = (D3D12_VIDEO_DECODE_HISTOGRAM_COMPONENT_FLAGS)0x7u;
   hr = d12v_caps(c, D3D12_FEATURE_VIDEO_DECODE_HISTOGRAM, &hg, sizeof(hg));
   d12v_line(c, "DECODE_HISTOGRAM profile=H264 format=NV12 size=1920x1080 hr=0x%08lx components=0x%x bins=%u bits=%u",
             (unsigned long)hr, (unsigned)hg.Components, hg.BinCount, hg.CounterBitDepth);
   if (FAILED(hr) && !d12v_pure_hr_unsupported(hr))
      d12v_fail(c, "DECODE_HISTOGRAM profile=H264 hr=0x%08lx", (unsigned long)hr);
   else if (!h264)
      d12v_own(c, FAILED(hr) || (unsigned)hg.Components == 0u,
               "DECODE_HISTOGRAM profile=H264 components=0x%x want=0x0 (H264 decode unavailable)",
               (unsigned)hg.Components);
   else
      d12v_own(c, (unsigned)hg.Components == 0x7u && hg.BinCount == 256u && hg.CounterBitDepth == 32u,
               "DECODE_HISTOGRAM profile=H264 components=0x%x/%u/%u want=0x7/256/32", (unsigned)hg.Components,
               hg.BinCount, hg.CounterBitDepth);

   /* 类 3：两侧 NV12、BT.709 有限范围，解码尺寸 1920×1080。能力查询的入参没有输出
    * 尺寸，范围的最大值取解码尺寸。 */
   memset(&cv, 0, sizeof(cv));
   cv.Configuration.DecodeProfile = D3D12_VIDEO_DECODE_PROFILE_H264;
   cv.Configuration.BitstreamEncryption = D3D12_BITSTREAM_ENCRYPTION_TYPE_NONE;
   cv.Configuration.InterlaceType = D3D12_VIDEO_FRAME_CODED_INTERLACE_TYPE_NONE;
   cv.DecodeSample.Width = 1920;
   cv.DecodeSample.Height = 1080;
   cv.DecodeSample.Format.Format = DXGI_FORMAT_NV12;
   cv.DecodeSample.Format.ColorSpace = DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709;
   cv.OutputFormat.Format = DXGI_FORMAT_NV12;
   cv.OutputFormat.ColorSpace = DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709;
   cv.FrameRate.Numerator = 30;
   cv.FrameRate.Denominator = 1;
   hr = d12v_caps(c, D3D12_FEATURE_VIDEO_DECODE_CONVERSION_SUPPORT, &cv, sizeof(cv));
   d12v_line(c, "DECODE_CONVERSION_SUPPORT profile=H264 NV12->NV12 size=1920x1080 hr=0x%08lx support=0x%x "
                "range=%ux%u..%ux%u flags=0x%x",
             (unsigned long)hr, (unsigned)cv.SupportFlags, cv.ScaleSupport.OutputSizeRange.MinWidth,
             cv.ScaleSupport.OutputSizeRange.MinHeight, cv.ScaleSupport.OutputSizeRange.MaxWidth,
             cv.ScaleSupport.OutputSizeRange.MaxHeight, (unsigned)cv.ScaleSupport.Flags);
   if (FAILED(hr) && !d12v_pure_hr_unsupported(hr))
      d12v_fail(c, "DECODE_CONVERSION_SUPPORT profile=H264 hr=0x%08lx", (unsigned long)hr);
   else if (!h264)
      d12v_own(c, FAILED(hr) || (cv.SupportFlags & D3D12_VIDEO_DECODE_CONVERSION_SUPPORT_FLAG_SUPPORTED) == 0,
               "DECODE_CONVERSION_SUPPORT profile=H264 support=0x%x want no 0x1 (H264 decode unavailable)",
               (unsigned)cv.SupportFlags);
   else
      d12v_own(c, (cv.SupportFlags & D3D12_VIDEO_DECODE_CONVERSION_SUPPORT_FLAG_SUPPORTED) != 0 &&
                     cv.ScaleSupport.OutputSizeRange.MinWidth == 2u &&
                     cv.ScaleSupport.OutputSizeRange.MinHeight == 2u &&
                     cv.ScaleSupport.OutputSizeRange.MaxWidth == 1920u &&
                     cv.ScaleSupport.OutputSizeRange.MaxHeight == 1080u &&
                     cv.ScaleSupport.Flags == D3D12_VIDEO_SCALE_SUPPORT_FLAG_EVEN_DIMENSIONS_ONLY,
               "DECODE_CONVERSION_SUPPORT profile=H264 support=0x%x range=%ux%u..%ux%u flags=0x%x "
               "want=0x1 2x2..1920x1080 0x2",
               (unsigned)cv.SupportFlags, cv.ScaleSupport.OutputSizeRange.MinWidth,
               cv.ScaleSupport.OutputSizeRange.MinHeight, cv.ScaleSupport.OutputSizeRange.MaxWidth,
               cv.ScaleSupport.OutputSizeRange.MaxHeight, (unsigned)cv.ScaleSupport.Flags);

   /* 类 3：输出 B8G8R8A8_UNORM 仍被拒。 */
   cv.OutputFormat.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
   cv.OutputFormat.ColorSpace = DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
   hr = d12v_caps(c, D3D12_FEATURE_VIDEO_DECODE_CONVERSION_SUPPORT, &cv, sizeof(cv));
   d12v_line(c, "DECODE_CONVERSION_SUPPORT profile=H264 NV12->B8G8R8A8_UNORM size=1920x1080 hr=0x%08lx support=0x%x",
             (unsigned long)hr, (unsigned)cv.SupportFlags);
   d12v_misc_unsupported(c, "DECODE_CONVERSION_SUPPORT NV12->B8G8R8A8_UNORM", hr, (unsigned)cv.SupportFlags);
}

static void
d12v_vcaps_decode(D12V_CTX *c)
{
   D3D12_FEATURE_DATA_VIDEO_DECODE_PROFILE_COUNT pc;
   D3D12_FEATURE_DATA_VIDEO_DECODE_PROFILES ps;
   GUID profiles[D12V_MAX_PROFILES];
   D12V_DECODE_SEEN seen;
   char gb[48], fb[16];
   HRESULT hr;

   if (!c->area.VideoDecodeSupport) {
      d12v_line(c, "skipped area_decode=0 area_hr=0x%08lx", (unsigned long)c->area_hr);
      d12v_reject(c, "decode_area", c->area_hr);
      return;
   }
   memset(&pc, 0, sizeof(pc));
   hr = d12v_caps(c, D3D12_FEATURE_VIDEO_DECODE_PROFILE_COUNT, &pc, sizeof(pc));
   d12v_line(c, "DECODE_PROFILE_COUNT hr=0x%08lx count=%u", (unsigned long)hr, pc.ProfileCount);
   if (FAILED(hr)) {
      d12v_fail(c, "DECODE_PROFILE_COUNT hr=0x%08lx", (unsigned long)hr);
      return;
   }
   memset(&ps, 0, sizeof(ps));
   memset(profiles, 0, sizeof(profiles));
   ps.ProfileCount = pc.ProfileCount < D12V_MAX_PROFILES ? pc.ProfileCount : D12V_MAX_PROFILES;
   ps.pProfiles = profiles;
   hr = ps.ProfileCount != 0 ? d12v_caps(c, D3D12_FEATURE_VIDEO_DECODE_PROFILES, &ps, sizeof(ps)) : S_OK;
   if (FAILED(hr)) {
      d12v_line(c, "DECODE_PROFILES hr=0x%08lx", (unsigned long)hr);
      d12v_fail(c, "DECODE_PROFILES hr=0x%08lx", (unsigned long)hr);
      return;
   }
   memset(&seen, 0, sizeof(seen));
   for (UINT i = 0; i < ps.ProfileCount; i++) {
      d12v_line(c, "DECODE_PROFILES index=%u profile=%s", i, d12v_guid_text(&profiles[i], gb, sizeof(gb)));
      d12v_decode_profile(c, &profiles[i], &seen);
   }

   /* 本驱动：计划内每一对按 -expect-* 判报没报；没有开关的格式按所在视频单元推（d12v_plan_expect） */
   for (unsigned k = 0; k < D12V_DECODE_PLAN_N; k++) {
      const D12V_DECODE_PLAN *p = &d12v_decode_plan[k];
      const int expect = d12v_plan_expect(c, p->expect);
      const D12V_JUDGE j = d12v_pure_expect(seen.reported[k], expect);

      d12v_line(c, "plan profile=%s format=%s reported=%d expect=%s judge=%s",
                d12v_pure_profile_name(p->profile), d12v_format_text(p->format, fb, sizeof(fb)), seen.reported[k],
                d12v_plan_expect_text(p->expect, expect), d12v_pure_judge_name(j));
      d12v_own(c, j != D12V_JUDGE_FAIL, "plan=%s/%s reported=%d expect=%s", d12v_pure_profile_name(p->profile),
               d12v_format_text(p->format, fb, sizeof(fb)), seen.reported[k],
               d12v_plan_expect_text(p->expect, expect));
   }
   /* 本驱动：不报计划外的 profile/格式对。名单只写进明细行，不符字段只写个数，免得长名单
    * 挤掉其后的不符字段（解码转换、直方图）。 */
   d12v_line(c, "unplanned count=%u pairs=%s", seen.unplanned, seen.unplanned_list);
   d12v_own(c, seen.unplanned == 0, "unplanned=%u want=0", seen.unplanned);
   d12v_decode_post_caps(c, &seen);
}

/* ---- vcaps_process ---------------------------------------------------------- */

/* YUV 格式取 BT.709 有限范围，RGB 格式取 BT.709 全幅 sRGB 伽马（RGB 没有有限范围的常用写法） */
static DXGI_COLOR_SPACE_TYPE
d12v_colorspace_709(DXGI_FORMAT f)
{
   return (f == DXGI_FORMAT_B8G8R8A8_UNORM || f == DXGI_FORMAT_R8G8B8A8_UNORM) ? DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709
                                                                               : DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709;
}

static void
d12v_vcaps_process(D12V_CTX *c)
{
   static const struct {
      DXGI_FORMAT in, out;
   } pairs[6] = {
      { DXGI_FORMAT_NV12, DXGI_FORMAT_B8G8R8A8_UNORM }, { DXGI_FORMAT_NV12, DXGI_FORMAT_NV12 },
      { DXGI_FORMAT_P010, DXGI_FORMAT_B8G8R8A8_UNORM }, { DXGI_FORMAT_YUY2, DXGI_FORMAT_B8G8R8A8_UNORM },
      { DXGI_FORMAT_AYUV, DXGI_FORMAT_B8G8R8A8_UNORM }, { DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_FORMAT_NV12 },
   };
   const unsigned need_feat = D3D12_VIDEO_PROCESS_FEATURE_FLAG_ALPHA_FILL | D3D12_VIDEO_PROCESS_FEATURE_FLAG_ALPHA_BLENDING |
                              D3D12_VIDEO_PROCESS_FEATURE_FLAG_ROTATION | D3D12_VIDEO_PROCESS_FEATURE_FLAG_FLIP;
   const unsigned need_filt = D3D12_VIDEO_PROCESS_FILTER_FLAG_BRIGHTNESS | D3D12_VIDEO_PROCESS_FILTER_FLAG_CONTRAST |
                              D3D12_VIDEO_PROCESS_FILTER_FLAG_HUE | D3D12_VIDEO_PROCESS_FILTER_FLAG_SATURATION;
   D3D12_FEATURE_DATA_VIDEO_PROCESS_MAX_INPUT_STREAMS ms;
   D3D12_FEATURE_DATA_VIDEO_PROCESS_REFERENCE_INFO ri;
   D3D12_FEATURE_DATA_VIDEO_PROCESSOR_SIZE1 sz;
   D3D12_VIDEO_PROCESS_INPUT_STREAM_DESC in_desc;
   D3D12_VIDEO_PROCESS_OUTPUT_STREAM_DESC out_desc;
   char fib[16], fob[16];
   const char *fi, *fo;
   HRESULT hr;

   if (!c->area.VideoProcessSupport) {
      d12v_line(c, "skipped area_process=0 area_hr=0x%08lx", (unsigned long)c->area_hr);
      d12v_reject(c, "process_area", c->area_hr);
      return;
   }
   for (unsigned k = 0; k < 6; k++) {
      D3D12_FEATURE_DATA_VIDEO_PROCESS_SUPPORT s;

      memset(&s, 0, sizeof(s));
      s.NodeIndex = 0;
      s.InputSample.Width = 1920;
      s.InputSample.Height = 1080;
      s.InputSample.Format.Format = pairs[k].in;
      s.InputSample.Format.ColorSpace = d12v_colorspace_709(pairs[k].in);
      s.InputFieldType = D3D12_VIDEO_FIELD_TYPE_NONE;
      s.InputStereoFormat = D3D12_VIDEO_FRAME_STEREO_FORMAT_NONE;
      s.InputFrameRate.Numerator = 30;
      s.InputFrameRate.Denominator = 1;
      s.OutputFormat.Format = pairs[k].out;
      s.OutputFormat.ColorSpace = d12v_colorspace_709(pairs[k].out);
      s.OutputStereoFormat = D3D12_VIDEO_FRAME_STEREO_FORMAT_NONE;
      s.OutputFrameRate.Numerator = 30;
      s.OutputFrameRate.Denominator = 1;
      hr = d12v_caps(c, D3D12_FEATURE_VIDEO_PROCESS_SUPPORT, &s, sizeof(s));
      fi = d12v_format_text(pairs[k].in, fib, sizeof(fib));
      fo = d12v_format_text(pairs[k].out, fob, sizeof(fob));
      d12v_line(c, "PROCESS_SUPPORT in=%s out=%s size=1920x1080 hr=0x%08lx support=0x%x feature=0x%x deinterlace=0x%x "
                   "filter=0x%x auto=0x%x scale_out=%ux%u..%ux%u scale_flags=0x%x",
                fi, fo, (unsigned long)hr, (unsigned)s.SupportFlags, (unsigned)s.FeatureSupport,
                (unsigned)s.DeinterlaceSupport, (unsigned)s.FilterSupport, (unsigned)s.AutoProcessingSupport,
                s.ScaleSupport.OutputSizeRange.MinWidth, s.ScaleSupport.OutputSizeRange.MinHeight,
                s.ScaleSupport.OutputSizeRange.MaxWidth, s.ScaleSupport.OutputSizeRange.MaxHeight,
                (unsigned)s.ScaleSupport.Flags);
      if (FAILED(hr)) {
         d12v_fail(c, "PROCESS_SUPPORT in=%s out=%s hr=0x%08lx", fi, fo, (unsigned long)hr);
         continue;
      }
      if (k == 0 && !(s.SupportFlags & D3D12_VIDEO_PROCESS_SUPPORT_FLAG_SUPPORTED))
         d12v_fail(c, "PROCESS_SUPPORT in=%s out=%s support=0x%x want SUPPORTED", fi, fo, (unsigned)s.SupportFlags);
      d12v_own(c, (s.SupportFlags & D3D12_VIDEO_PROCESS_SUPPORT_FLAG_SUPPORTED) != 0, "%s->%s support=0x%x want=1", fi,
               fo, (unsigned)s.SupportFlags);
      /* 特性、去隔行与滤镜只在主路径 NV12 → B8G8R8A8 一组上核 */
      if (k == 0) {
         d12v_own(c, ((unsigned)s.FeatureSupport & need_feat) == need_feat, "%s->%s feature=0x%x want_bits=0x%x", fi, fo,
                  (unsigned)s.FeatureSupport, need_feat);
         d12v_own(c, (s.DeinterlaceSupport & D3D12_VIDEO_PROCESS_DEINTERLACE_FLAG_BOB) != 0,
                  "%s->%s deinterlace=0x%x want BOB", fi, fo, (unsigned)s.DeinterlaceSupport);
         d12v_own(c, ((unsigned)s.FilterSupport & need_filt) == need_filt, "%s->%s filter=0x%x want_bits=0x%x", fi, fo,
                  (unsigned)s.FilterSupport, need_filt);
      }
   }

   memset(&ms, 0, sizeof(ms));
   hr = d12v_caps(c, D3D12_FEATURE_VIDEO_PROCESS_MAX_INPUT_STREAMS, &ms, sizeof(ms));
   d12v_line(c, "PROCESS_MAX_INPUT_STREAMS hr=0x%08lx max=%u", (unsigned long)hr, ms.MaxInputStreams);
   if (FAILED(hr) || ms.MaxInputStreams < 1)
      d12v_fail(c, "PROCESS_MAX_INPUT_STREAMS hr=0x%08lx max=%u want>=1", (unsigned long)hr, ms.MaxInputStreams);
   else
      d12v_own(c, ms.MaxInputStreams == 8, "max_input_streams=%u want=8", ms.MaxInputStreams);

   /* 参考帧需求：入参照 mesa 建处理器前的查询（去隔行 BOB，不开滤镜与特性，帧率 30/1） */
   memset(&ri, 0, sizeof(ri));
   ri.NodeIndex = 0;
   ri.DeinterlaceMode = D3D12_VIDEO_PROCESS_DEINTERLACE_FLAG_BOB;
   ri.Filters = D3D12_VIDEO_PROCESS_FILTER_FLAG_NONE;
   ri.FeatureSupport = D3D12_VIDEO_PROCESS_FEATURE_FLAG_NONE;
   ri.InputFrameRate.Numerator = 30;
   ri.InputFrameRate.Denominator = 1;
   ri.OutputFrameRate.Numerator = 30;
   ri.OutputFrameRate.Denominator = 1;
   ri.EnableAutoProcessing = FALSE;
   hr = d12v_caps(c, D3D12_FEATURE_VIDEO_PROCESS_REFERENCE_INFO, &ri, sizeof(ri));
   d12v_line(c, "PROCESS_REFERENCE_INFO deinterlace=BOB hr=0x%08lx past=%u future=%u", (unsigned long)hr, ri.PastFrames,
             ri.FutureFrames);
   d12v_own(c, SUCCEEDED(hr) && ri.PastFrames == 0 && ri.FutureFrames == 0, "reference_info hr=0x%08lx past=%u future=%u want=0/0",
            (unsigned long)hr, ri.PastFrames, ri.FutureFrames);

   /* 处理器的内存需求：一路 NV12 1920×1080 输入 → B8G8R8A8 输出 */
   memset(&in_desc, 0, sizeof(in_desc));
   in_desc.Format = DXGI_FORMAT_NV12;
   in_desc.ColorSpace = DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709;
   in_desc.SourceAspectRatio.Numerator = 1;
   in_desc.SourceAspectRatio.Denominator = 1;
   in_desc.DestinationAspectRatio.Numerator = 1;
   in_desc.DestinationAspectRatio.Denominator = 1;
   in_desc.FrameRate.Numerator = 30;
   in_desc.FrameRate.Denominator = 1;
   in_desc.SourceSizeRange.MaxWidth = 1920;
   in_desc.SourceSizeRange.MaxHeight = 1080;
   in_desc.SourceSizeRange.MinWidth = 1920;
   in_desc.SourceSizeRange.MinHeight = 1080;
   in_desc.DestinationSizeRange = in_desc.SourceSizeRange;
   in_desc.StereoFormat = D3D12_VIDEO_FRAME_STEREO_FORMAT_NONE;
   in_desc.FieldType = D3D12_VIDEO_FIELD_TYPE_NONE;
   in_desc.DeinterlaceMode = D3D12_VIDEO_PROCESS_DEINTERLACE_FLAG_NONE;
   memset(&out_desc, 0, sizeof(out_desc));
   out_desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
   out_desc.ColorSpace = DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
   out_desc.AlphaFillMode = D3D12_VIDEO_PROCESS_ALPHA_FILL_MODE_OPAQUE;
   out_desc.FrameRate.Numerator = 30;
   out_desc.FrameRate.Denominator = 1;
   memset(&sz, 0, sizeof(sz));
   sz.NodeMask = 0;
   sz.pOutputStreamDesc = &out_desc;
   sz.NumInputStreamDescs = 1;
   sz.pInputStreamDescs = &in_desc;
   sz.Protected = FALSE;
   hr = d12v_caps(c, D3D12_FEATURE_VIDEO_PROCESSOR_SIZE1, &sz, sizeof(sz));
   d12v_line(c, "PROCESSOR_SIZE1 in=NV12 out=B8G8R8A8_UNORM size=1920x1080 hr=0x%08lx l0=%llu l1=%llu",
             (unsigned long)hr, (unsigned long long)sz.MemoryPoolL0Size, (unsigned long long)sz.MemoryPoolL1Size);
   d12v_own(c, SUCCEEDED(hr), "processor_size1 hr=0x%08lx", (unsigned long)hr);
}

/* ---- vcaps_misc ------------------------------------------------------------- */

/* 本进程编译目标机器码与 IsWow64Process2 宿主机器码对应的视频架构 IOCoherent 期望。
 * 不调用 GetNativeSystemInfo：未签名 32 位进程在 ARM64 宿主上调用它会收到伪装的 AMD64。 */
static int
d12v_want_arch_iocoherent(void)
{
#if defined(_M_ARM64)
   const USHORT proc = IMAGE_FILE_MACHINE_ARM64;
#elif defined(_M_X64)
   const USHORT proc = IMAGE_FILE_MACHINE_AMD64;
#elif defined(_M_IX86)
   const USHORT proc = IMAGE_FILE_MACHINE_I386;
#else
   const USHORT proc = IMAGE_FILE_MACHINE_UNKNOWN;
#endif
   USHORT pm = 0, hm = 0;
   const USHORT host = (IsWow64Process2(GetCurrentProcess(), &pm, &hm) && hm != IMAGE_FILE_MACHINE_UNKNOWN) ? hm : proc;

   return d12v_pure_arch_iocoherent(proc, host);
}

static void
d12v_vcaps_misc(D12V_CTX *c)
{
   D3D12_FEATURE_DATA_VIDEO_MOTION_ESTIMATOR me;
   D3D12_FEATURE_DATA_VIDEO_EXTENSION_COMMAND_COUNT ec;
   D3D12_FEATURE_DATA_VIDEO_DECODE_PROTECTED_RESOURCES dp;
   D3D12_FEATURE_DATA_VIDEO_PROCESS_PROTECTED_RESOURCES pp;
   D3D12_FEATURE_DATA_VIDEO_ARCHITECTURE ar;
   HRESULT hr;
   int want_ioc;

   memset(&me, 0, sizeof(me));
   me.NodeIndex = 0;
   me.InputFormat = DXGI_FORMAT_NV12;
   hr = d12v_caps(c, D3D12_FEATURE_VIDEO_MOTION_ESTIMATOR, &me, sizeof(me));
   d12v_line(c, "MOTION_ESTIMATOR format=NV12 hr=0x%08lx block_sizes=0x%x precision=0x%x range=%ux%u..%ux%u",
             (unsigned long)hr, (unsigned)me.BlockSizeFlags, (unsigned)me.PrecisionFlags, me.SizeRange.MinWidth,
             me.SizeRange.MinHeight, me.SizeRange.MaxWidth, me.SizeRange.MaxHeight);
   d12v_misc_unsupported(c, "MOTION_ESTIMATOR", hr, (unsigned)me.BlockSizeFlags | (unsigned)me.PrecisionFlags);

   memset(&ec, 0, sizeof(ec));
   ec.NodeIndex = 0;
   hr = d12v_caps(c, D3D12_FEATURE_VIDEO_EXTENSION_COMMAND_COUNT, &ec, sizeof(ec));
   d12v_line(c, "EXTENSION_COMMAND_COUNT hr=0x%08lx count=%u", (unsigned long)hr, ec.CommandCount);
   if (FAILED(hr) && !d12v_pure_hr_unsupported(hr))
      d12v_fail(c, "EXTENSION_COMMAND_COUNT hr=0x%08lx", (unsigned long)hr);
   d12v_own(c, SUCCEEDED(hr) && ec.CommandCount == 0, "extension_commands hr=0x%08lx count=%u want=0",
            (unsigned long)hr, ec.CommandCount);

   memset(&dp, 0, sizeof(dp));
   dp.NodeIndex = 0;
   dp.Configuration.DecodeProfile = D3D12_VIDEO_DECODE_PROFILE_H264;
   dp.Configuration.BitstreamEncryption = D3D12_BITSTREAM_ENCRYPTION_TYPE_NONE;
   dp.Configuration.InterlaceType = D3D12_VIDEO_FRAME_CODED_INTERLACE_TYPE_NONE;
   hr = d12v_caps(c, D3D12_FEATURE_VIDEO_DECODE_PROTECTED_RESOURCES, &dp, sizeof(dp));
   d12v_line(c, "DECODE_PROTECTED_RESOURCES profile=H264 hr=0x%08lx support=0x%x", (unsigned long)hr,
             (unsigned)dp.SupportFlags);
   d12v_misc_unsupported(c, "DECODE_PROTECTED_RESOURCES", hr, (unsigned)dp.SupportFlags);

   memset(&pp, 0, sizeof(pp));
   pp.NodeIndex = 0;
   hr = d12v_caps(c, D3D12_FEATURE_VIDEO_PROCESS_PROTECTED_RESOURCES, &pp, sizeof(pp));
   d12v_line(c, "PROCESS_PROTECTED_RESOURCES hr=0x%08lx support=0x%x", (unsigned long)hr, (unsigned)pp.SupportFlags);
   d12v_misc_unsupported(c, "PROCESS_PROTECTED_RESOURCES", hr, (unsigned)pp.SupportFlags);

   memset(&ar, 0, sizeof(ar));
   hr = d12v_caps(c, D3D12_FEATURE_VIDEO_ARCHITECTURE, &ar, sizeof(ar));
   d12v_line(c, "ARCHITECTURE hr=0x%08lx io_coherent=%d", (unsigned long)hr, ar.IOCoherent ? 1 : 0);
   if (FAILED(hr) && !d12v_pure_hr_unsupported(hr))
      d12v_fail(c, "ARCHITECTURE hr=0x%08lx", (unsigned long)hr);
   want_ioc = d12v_want_arch_iocoherent();
   d12v_own(c, SUCCEEDED(hr) && (ar.IOCoherent ? 1 : 0) == want_ioc, "architecture hr=0x%08lx io_coherent=%d want=%d",
            (unsigned long)hr, ar.IOCoherent ? 1 : 0, want_ioc);
}

/* ---- 编码：vcaps_encode_h264、vcaps_encode_hevc、vcaps_repeat --------------------
 * 一条"查询序列"按 mesa d3d12 驱动 d3d12_has_video_encode_support 的次序查一个 codec 的一个
 * profile（mesa-26.0.8\src\gallium\drivers\d3d12\d3d12_video_screen.cpp）：
 *   H.264：ENCODER_CODEC → ENCODER_PROFILE_LEVEL → OUTPUT_RESOLUTION_RATIOS_COUNT →
 *          OUTPUT_RESOLUTION → FRAME_SUBREGION_LAYOUT_MODE（四种切片方式）→ ENCODER_SUPPORT1 →
 *          CODEC_PICTURE_CONTROL_SUPPORT → CODEC_CONFIGURATION_SUPPORT；
 *   HEVC： ENCODER_CODEC → ENCODER_PROFILE_LEVEL → FRAME_SUBREGION_LAYOUT_MODE（四种）→
 *          CODEC_PICTURE_CONTROL_SUPPORT → CODEC_CONFIGURATION_SUPPORT（逐组试，取第一组
 *          IsSupported 的）→ OUTPUT_RESOLUTION_RATIOS_COUNT → OUTPUT_RESOLUTION → ENCODER_SUPPORT1；
 * 两者之后都是 ENCODER_INPUT_FORMAT（NV12，mesa 在上面一串通过后由 is_video_format_supported
 * 查）与 ENCODER_RESOURCE_REQUIREMENTS（mesa 建编码器时查，d3d12_video_enc.cpp）。mesa 在
 * ENCODER_CODEC 或 PROFILE_LEVEL 不支持时停下，HEVC 另在没有一组配置支持时停下；序列照停。
 * 序列末尾另查 mesa 这一串里没有、本驱动的取值表里有的几项：FULL_FRAME 的切片方式、P010 输入、
 * 两种帧内刷新方式、ENCODER_HEAP_SIZE；每个 codec 的第一条序列再查五种码率控制方式、不支持的
 * profile（H.264 HIGH_10、HEVC MAIN10），HEVC 另查 AV1 的 ENCODER_CODEC。
 *
 * 与 mesa 的不同：
 *   - SDK 26100 没有 ENCODER_SUPPORT2 与 RESOURCE_REQUIREMENTS1，探针直接查 ENCODER_SUPPORT1 与
 *     RESOURCE_REQUIREMENTS（mesa 先查新版本，失败时回退到这两个）。
 *   - ENCODER_SUPPORT1 的入参取 MF 编码一路的首帧：1920×1080、30/1、CBR 4 Mbit/s、FULL_FRAME、
 *     IPPP（GOP 60、P 帧间隔 1、H.264 POC 类型 2），而不是 mesa 能力查询用的 CQP、60/1、最大分辨率、
 *     全帧内；MF 缺省用 CBR，协商时码率方式不回退，所以本驱动必须收这一组。H.264 的编码配置照 mesa
 *     的能力查询填 0（CAVLC、去块方式 0）；HEVC 照 mesa 取协商出的一组，标志
 *     DISABLE_LOOP_FILTER_ACROSS_SLICES（该组要求 AMP 时另加 USE_ASYMETRIC_MOTION_PARTITION）。
 *   - HEVC 的配置组：本驱动的一组（CU 8～64、TU 4～32、变换层次深度 0/0）在前，mesa 的六组在后。 */

#define D12V_HEVC_SETS 7
#define D12V_REPEAT_ROUNDS 35

/* HEVC 依次试的配置组：第 0 组是本驱动收的一组，第 1～6 组照 mesa
 * d3d12_video_encode_get_hevc_codec_support 的 hevcConfigurationSets */
static const D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT_HEVC d12v_hevc_sets[D12V_HEVC_SETS] = {
   { D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT_HEVC_FLAG_NONE, D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_CUSIZE_8x8,
     D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_CUSIZE_64x64, D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_TUSIZE_4x4,
     D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_TUSIZE_32x32, 0u, 0u },
   { D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT_HEVC_FLAG_NONE, D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_CUSIZE_16x16,
     D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_CUSIZE_32x32, D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_TUSIZE_4x4,
     D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_TUSIZE_32x32, 3u, 3u },
   { D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT_HEVC_FLAG_NONE, D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_CUSIZE_8x8,
     D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_CUSIZE_32x32, D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_TUSIZE_4x4,
     D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_TUSIZE_32x32, 3u, 3u },
   { D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT_HEVC_FLAG_NONE, D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_CUSIZE_8x8,
     D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_CUSIZE_32x32, D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_TUSIZE_4x4,
     D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_TUSIZE_32x32, 0u, 0u },
   { D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT_HEVC_FLAG_NONE, D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_CUSIZE_8x8,
     D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_CUSIZE_32x32, D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_TUSIZE_4x4,
     D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_TUSIZE_32x32, 2u, 2u },
   { D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT_HEVC_FLAG_NONE, D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_CUSIZE_8x8,
     D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_CUSIZE_64x64, D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_TUSIZE_4x4,
     D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_TUSIZE_32x32, 2u, 2u },
   { D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT_HEVC_FLAG_NONE, D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_CUSIZE_8x8,
     D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_CUSIZE_64x64, D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_TUSIZE_4x4,
     D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_TUSIZE_32x32, 4u, 4u },
};

/* mesa 查切片方式的次序，最后加上本驱动唯一支持的 FULL_FRAME */
static const D3D12_VIDEO_ENCODER_FRAME_SUBREGION_LAYOUT_MODE d12v_layout_modes[5] = {
   D3D12_VIDEO_ENCODER_FRAME_SUBREGION_LAYOUT_MODE_UNIFORM_PARTITIONING_SUBREGIONS_PER_FRAME,
   D3D12_VIDEO_ENCODER_FRAME_SUBREGION_LAYOUT_MODE_UNIFORM_PARTITIONING_ROWS_PER_SUBREGION,
   D3D12_VIDEO_ENCODER_FRAME_SUBREGION_LAYOUT_MODE_SQUARE_UNITS_PER_SUBREGION_ROW_UNALIGNED,
   D3D12_VIDEO_ENCODER_FRAME_SUBREGION_LAYOUT_MODE_BYTES_PER_SUBREGION,
   D3D12_VIDEO_ENCODER_FRAME_SUBREGION_LAYOUT_MODE_FULL_FRAME,
};
static const char *const d12v_layout_names[5] = { "SUBREGIONS_PER_FRAME", "ROWS_PER_SUBREGION", "SQUARE_UNITS_ROW_UNALIGNED",
                                                  "BYTES_PER_SUBREGION", "FULL_FRAME" };
static const char *const d12v_rc_names[5] = { "ABSOLUTE_QP_MAP", "CQP", "CBR", "VBR", "QVBR" };

/* 一条查询序列：要查的 codec 与 profile */
typedef struct D12V_ENC_SEQ {
   D3D12_VIDEO_ENCODER_CODEC codec;
   unsigned profile;  /* D3D12_VIDEO_ENCODER_PROFILE_H264 或 _HEVC */
   unsigned bad_profile; /* 本驱动不支持、另查一次的 profile（H.264 HIGH_10、HEVC MAIN10） */
   int codec_extras;  /* 1 = 这个 codec 的第一条序列，另查与 profile 无关的几项 */
} D12V_ENC_SEQ;

static const D12V_ENC_SEQ d12v_seq_h264[2] = {
   { D3D12_VIDEO_ENCODER_CODEC_H264, D3D12_VIDEO_ENCODER_PROFILE_H264_MAIN, D3D12_VIDEO_ENCODER_PROFILE_H264_HIGH_10, 1 },
   { D3D12_VIDEO_ENCODER_CODEC_H264, D3D12_VIDEO_ENCODER_PROFILE_H264_HIGH, D3D12_VIDEO_ENCODER_PROFILE_H264_HIGH_10, 0 },
};
static const D12V_ENC_SEQ d12v_seq_hevc[1] = {
   { D3D12_VIDEO_ENCODER_CODEC_HEVC, D3D12_VIDEO_ENCODER_PROFILE_HEVC_MAIN, D3D12_VIDEO_ENCODER_PROFILE_HEVC_MAIN10, 1 },
};

/* 一条序列的全部出参。整体清零后逐字段写，vcaps_repeat 按字节比较；不存指针。 */
typedef struct D12V_ENC_REC {
   int stop; /* 序列停在哪一步之后：0 = 走完，1 = ENCODER_CODEC，2 = PROFILE_LEVEL，3 = 配置组 */
   HRESULT hr_codec;
   BOOL codec;
   HRESULT hr_pl;
   BOOL pl;
   UINT min_level, max_level, min_tier, max_tier;
   HRESULT hr_ratios;
   UINT ratios;
   HRESULT hr_res;
   BOOL res;
   UINT min_w, min_h, max_w, max_h, w_mult, h_mult;
   HRESULT hr_layout[5];
   BOOL layout[5];
   HRESULT hr_pic;
   BOOL pic;
   UINT l0_p, l0_b, l1_b, ltr, dpb;
   HRESULT hr_cfg[D12V_HEVC_SETS];
   BOOL cfg[D12V_HEVC_SETS];
   D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT_H264 h264cfg;
   D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT_HEVC hevccfg[D12V_HEVC_SETS];
   int chosen; /* HEVC 协商出的组号；没有一组支持时为 -1 */
   HRESULT hr_sup;
   UINT sup_validation, sup_flags, sug_profile, sug_level, sug_tier, max_qvs;
   D3D12_FEATURE_DATA_VIDEO_ENCODER_RESOLUTION_SUPPORT_LIMITS lim;
   HRESULT hr_in[2]; /* NV12、P010 */
   BOOL in[2];
   HRESULT hr_rr;
   BOOL rr;
   UINT bs_align, md_align, md_size;
   HRESULT hr_ir[2]; /* NONE、ROW_BASED */
   BOOL ir[2];
   HRESULT hr_heap;
   BOOL heap;
   UINT64 heap_l0, heap_l1;
   HRESULT hr_rc[5]; /* 码率控制方式 0～4，只在 codec_extras 时查 */
   BOOL rc[5];
   HRESULT hr_bad;   /* bad_profile 的 PROFILE_LEVEL，只在 codec_extras 时查 */
   BOOL bad;
   HRESULT hr_av1;   /* AV1 的 ENCODER_CODEC，只在 HEVC 的 codec_extras 时查 */
   BOOL av1;
} D12V_ENC_REC;

/* 一条序列的入参（profile、level 与编码配置的存储，各查询的指针指向这里） */
typedef struct D12V_ENC_Q {
   D12V_CTX *c;
   const D12V_ENC_SEQ *s;
   int print;
   D12V_ENC_REC *r;
   D3D12_VIDEO_ENCODER_PROFILE_H264 p264;
   D3D12_VIDEO_ENCODER_PROFILE_HEVC p265;
   D3D12_VIDEO_ENCODER_PROFILE_DESC prof;
   D3D12_VIDEO_ENCODER_LEVELS_H264 lv264[2];             /* 最小、最大 */
   D3D12_VIDEO_ENCODER_LEVEL_TIER_CONSTRAINTS_HEVC lv265[2]; /* 最小、最大 */
   D3D12_VIDEO_ENCODER_LEVEL_SETTING lmin, lmax;
   D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_H264 cfg264;
   D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC cfg265;
} D12V_ENC_Q;

/* 序列的明细行：只在 print 为 1 时打（vcaps_repeat 不打） */
#if defined(__clang__) || defined(__GNUC__)
__attribute__((format(__printf__, 2, 3)))
#endif
static void
d12v_eq_line(const D12V_ENC_Q *q, const char *fmt, ...)
{
   char buf[1024];
   va_list ap;

   if (!q->print)
      return;
   va_start(ap, fmt);
   vsnprintf(buf, sizeof(buf), fmt, ap);
   va_end(ap);
   d12v_line(q->c, "%s", buf);
}

static const char *
d12v_eq_codec(const D12V_ENC_Q *q)
{
   return d12v_pure_enc_codec_name((unsigned)q->s->codec);
}

static const char *
d12v_eq_profile(const D12V_ENC_Q *q)
{
   return d12v_pure_enc_profile_name((unsigned)q->s->codec, q->s->profile);
}

/* ENCODER_PROFILE_LEVEL：profile 由 prof 给出，最小与最大 level 写进 lv（两项） */
static HRESULT
d12v_eq_profile_level(const D12V_ENC_Q *q, const D3D12_VIDEO_ENCODER_PROFILE_DESC *prof,
                      D3D12_VIDEO_ENCODER_LEVEL_SETTING *lmin, D3D12_VIDEO_ENCODER_LEVEL_SETTING *lmax, BOOL *supported)
{
   D3D12_FEATURE_DATA_VIDEO_ENCODER_PROFILE_LEVEL pl;
   HRESULT hr;

   memset(&pl, 0, sizeof(pl));
   pl.NodeIndex = 0;
   pl.Codec = q->s->codec;
   pl.Profile = *prof;
   pl.MinSupportedLevel = *lmin;
   pl.MaxSupportedLevel = *lmax;
   hr = d12v_caps(q->c, D3D12_FEATURE_VIDEO_ENCODER_PROFILE_LEVEL, &pl, sizeof(pl));
   *supported = pl.IsSupported;
   return hr;
}

static void
d12v_eq_resolution(D12V_ENC_Q *q)
{
   D12V_ENC_REC *r = q->r;
   D3D12_FEATURE_DATA_VIDEO_ENCODER_OUTPUT_RESOLUTION_RATIOS_COUNT rc;
   D3D12_FEATURE_DATA_VIDEO_ENCODER_OUTPUT_RESOLUTION res;
   D3D12_VIDEO_ENCODER_PICTURE_RESOLUTION_RATIO_DESC ratios[16];

   memset(&rc, 0, sizeof(rc));
   rc.Codec = q->s->codec;
   r->hr_ratios = d12v_caps(q->c, D3D12_FEATURE_VIDEO_ENCODER_OUTPUT_RESOLUTION_RATIOS_COUNT, &rc, sizeof(rc));
   r->ratios = rc.ResolutionRatiosCount;
   d12v_eq_line(q, "ENCODER_OUTPUT_RESOLUTION_RATIOS_COUNT codec=%s hr=0x%08lx count=%u", d12v_eq_codec(q),
                (unsigned long)r->hr_ratios, r->ratios);
   memset(&res, 0, sizeof(res));
   memset(ratios, 0, sizeof(ratios));
   res.Codec = q->s->codec;
   res.ResolutionRatiosCount = r->ratios < 16u ? r->ratios : 16u;
   res.pResolutionRatios = res.ResolutionRatiosCount != 0 ? ratios : NULL;
   r->hr_res = d12v_caps(q->c, D3D12_FEATURE_VIDEO_ENCODER_OUTPUT_RESOLUTION, &res, sizeof(res));
   r->res = res.IsSupported;
   r->min_w = res.MinResolutionSupported.Width;
   r->min_h = res.MinResolutionSupported.Height;
   r->max_w = res.MaxResolutionSupported.Width;
   r->max_h = res.MaxResolutionSupported.Height;
   r->w_mult = res.ResolutionWidthMultipleRequirement;
   r->h_mult = res.ResolutionHeightMultipleRequirement;
   d12v_eq_line(q, "ENCODER_OUTPUT_RESOLUTION codec=%s hr=0x%08lx supported=%d min=%ux%u max=%ux%u multiple=%u/%u",
                d12v_eq_codec(q), (unsigned long)r->hr_res, r->res ? 1 : 0, r->min_w, r->min_h, r->max_w, r->max_h,
                r->w_mult, r->h_mult);
}

/* 切片方式：first、count 是 d12v_layout_modes 的下标范围 */
static void
d12v_eq_layouts(D12V_ENC_Q *q, unsigned first, unsigned count)
{
   for (unsigned k = first; k < first + count; k++) {
      D3D12_FEATURE_DATA_VIDEO_ENCODER_FRAME_SUBREGION_LAYOUT_MODE lm;

      memset(&lm, 0, sizeof(lm));
      lm.Codec = q->s->codec;
      lm.Profile = q->prof;
      lm.Level = q->lmax;
      lm.SubregionMode = d12v_layout_modes[k];
      q->r->hr_layout[k] = d12v_caps(q->c, D3D12_FEATURE_VIDEO_ENCODER_FRAME_SUBREGION_LAYOUT_MODE, &lm, sizeof(lm));
      q->r->layout[k] = lm.IsSupported;
      d12v_eq_line(q, "ENCODER_FRAME_SUBREGION_LAYOUT_MODE codec=%s profile=%s mode=%s hr=0x%08lx supported=%d",
                   d12v_eq_codec(q), d12v_eq_profile(q), d12v_layout_names[k], (unsigned long)q->r->hr_layout[k],
                   lm.IsSupported ? 1 : 0);
   }
}

static void
d12v_eq_picture_control(D12V_ENC_Q *q)
{
   D12V_ENC_REC *r = q->r;
   D3D12_FEATURE_DATA_VIDEO_ENCODER_CODEC_PICTURE_CONTROL_SUPPORT pc;
   D3D12_VIDEO_ENCODER_CODEC_PICTURE_CONTROL_SUPPORT_H264 h264;
   D3D12_VIDEO_ENCODER_CODEC_PICTURE_CONTROL_SUPPORT_HEVC hevc;

   memset(&pc, 0, sizeof(pc));
   memset(&h264, 0, sizeof(h264));
   memset(&hevc, 0, sizeof(hevc));
   pc.Codec = q->s->codec;
   pc.Profile = q->prof;
   if (q->s->codec == D3D12_VIDEO_ENCODER_CODEC_H264) {
      pc.PictureSupport.DataSize = (UINT)sizeof(h264);
      pc.PictureSupport.pH264Support = &h264;
   } else {
      pc.PictureSupport.DataSize = (UINT)sizeof(hevc);
      pc.PictureSupport.pHEVCSupport = &hevc;
   }
   r->hr_pic = d12v_caps(q->c, D3D12_FEATURE_VIDEO_ENCODER_CODEC_PICTURE_CONTROL_SUPPORT, &pc, sizeof(pc));
   r->pic = pc.IsSupported;
   if (q->s->codec == D3D12_VIDEO_ENCODER_CODEC_H264) {
      r->l0_p = h264.MaxL0ReferencesForP;
      r->l0_b = h264.MaxL0ReferencesForB;
      r->l1_b = h264.MaxL1ReferencesForB;
      r->ltr = h264.MaxLongTermReferences;
      r->dpb = h264.MaxDPBCapacity;
   } else {
      r->l0_p = hevc.MaxL0ReferencesForP;
      r->l0_b = hevc.MaxL0ReferencesForB;
      r->l1_b = hevc.MaxL1ReferencesForB;
      r->ltr = hevc.MaxLongTermReferences;
      r->dpb = hevc.MaxDPBCapacity;
   }
   d12v_eq_line(q, "ENCODER_CODEC_PICTURE_CONTROL_SUPPORT codec=%s profile=%s hr=0x%08lx supported=%d l0_p=%u l0_b=%u "
                   "l1_b=%u ltr=%u dpb=%u",
                d12v_eq_codec(q), d12v_eq_profile(q), (unsigned long)r->hr_pic, r->pic ? 1 : 0, r->l0_p, r->l0_b,
                r->l1_b, r->ltr, r->dpb);
}

/* CODEC_CONFIGURATION_SUPPORT。H.264 查一次；HEVC 逐组试，取第一组 IsSupported 的（之后的组
 * 照样查并打印，供与本驱动比对），协商出的一组写进 q->cfg265。返回是否有可用的配置。 */
static int
d12v_eq_config(D12V_ENC_Q *q)
{
   D12V_ENC_REC *r = q->r;
   D3D12_FEATURE_DATA_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT cs;

   r->chosen = -1;
   if (q->s->codec == D3D12_VIDEO_ENCODER_CODEC_H264) {
      memset(&cs, 0, sizeof(cs));
      cs.Codec = q->s->codec;
      cs.Profile = q->prof;
      cs.CodecSupportLimits.DataSize = (UINT)sizeof(r->h264cfg);
      cs.CodecSupportLimits.pH264Support = &r->h264cfg;
      r->hr_cfg[0] = d12v_caps(q->c, D3D12_FEATURE_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT, &cs, sizeof(cs));
      r->cfg[0] = cs.IsSupported;
      if (SUCCEEDED(r->hr_cfg[0]) && cs.IsSupported)
         r->chosen = 0;
      d12v_eq_line(q, "ENCODER_CODEC_CONFIGURATION_SUPPORT codec=H264 profile=%s hr=0x%08lx supported=%d flags=0x%x "
                      "deblocking_modes=0x%x",
                   d12v_eq_profile(q), (unsigned long)r->hr_cfg[0], r->cfg[0] ? 1 : 0, (unsigned)r->h264cfg.SupportFlags,
                   (unsigned)r->h264cfg.DisableDeblockingFilterSupportedModes);
      return r->chosen == 0;
   }
   for (unsigned k = 0; k < D12V_HEVC_SETS; k++) {
      D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT_HEVC *h = &r->hevccfg[k];

      *h = d12v_hevc_sets[k];
      memset(&cs, 0, sizeof(cs));
      cs.Codec = q->s->codec;
      cs.Profile = q->prof;
      cs.CodecSupportLimits.DataSize = (UINT)sizeof(*h);
      cs.CodecSupportLimits.pHEVCSupport = h;
      r->hr_cfg[k] = d12v_caps(q->c, D3D12_FEATURE_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT, &cs, sizeof(cs));
      r->cfg[k] = cs.IsSupported;
      if (r->chosen < 0 && SUCCEEDED(r->hr_cfg[k]) && cs.IsSupported)
         r->chosen = (int)k;
      d12v_eq_line(q, "ENCODER_CODEC_CONFIGURATION_SUPPORT codec=HEVC profile=%s set=%u%s cu=%u..%u tu=%u..%u depth=%u/%u "
                      "hr=0x%08lx supported=%d flags=0x%x",
                   d12v_eq_profile(q), k, k == 0 ? "(driver)" : "(mesa)", 8u << (unsigned)d12v_hevc_sets[k].MinLumaCodingUnitSize,
                   8u << (unsigned)d12v_hevc_sets[k].MaxLumaCodingUnitSize,
                   4u << (unsigned)d12v_hevc_sets[k].MinLumaTransformUnitSize,
                   4u << (unsigned)d12v_hevc_sets[k].MaxLumaTransformUnitSize,
                   (unsigned)d12v_hevc_sets[k].max_transform_hierarchy_depth_inter,
                   (unsigned)d12v_hevc_sets[k].max_transform_hierarchy_depth_intra, (unsigned long)r->hr_cfg[k],
                   r->cfg[k] ? 1 : 0, (unsigned)h->SupportFlags);
   }
   if (r->chosen < 0)
      return 0;
   {
      const D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT_HEVC *h = &r->hevccfg[r->chosen];

      memset(&q->cfg265, 0, sizeof(q->cfg265));
      q->cfg265.ConfigurationFlags = D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_FLAG_DISABLE_LOOP_FILTER_ACROSS_SLICES;
      if (h->SupportFlags & D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT_HEVC_FLAG_ASYMETRIC_MOTION_PARTITION_REQUIRED)
         q->cfg265.ConfigurationFlags |= D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_HEVC_FLAG_USE_ASYMETRIC_MOTION_PARTITION;
      q->cfg265.MinLumaCodingUnitSize = h->MinLumaCodingUnitSize;
      q->cfg265.MaxLumaCodingUnitSize = h->MaxLumaCodingUnitSize;
      q->cfg265.MinLumaTransformUnitSize = h->MinLumaTransformUnitSize;
      q->cfg265.MaxLumaTransformUnitSize = h->MaxLumaTransformUnitSize;
      q->cfg265.max_transform_hierarchy_depth_inter = h->max_transform_hierarchy_depth_inter;
      q->cfg265.max_transform_hierarchy_depth_intra = h->max_transform_hierarchy_depth_intra;
   }
   return 1;
}

/* ENCODER_SUPPORT1：1920×1080、NV12、30/1、CBR 4 Mbit/s、FULL_FRAME、IPPP（GOP 60）、DPB 1 帧 */
static void
d12v_eq_support1(D12V_ENC_Q *q)
{
   D12V_ENC_REC *r = q->r;
   D3D12_FEATURE_DATA_VIDEO_ENCODER_SUPPORT1 sp;
   D3D12_VIDEO_ENCODER_RATE_CONTROL_CBR cbr;
   D3D12_VIDEO_ENCODER_SEQUENCE_GOP_STRUCTURE_H264 g264;
   D3D12_VIDEO_ENCODER_SEQUENCE_GOP_STRUCTURE_HEVC g265;
   D3D12_VIDEO_ENCODER_PICTURE_RESOLUTION_DESC res;
   D3D12_FEATURE_DATA_VIDEO_ENCODER_RESOLUTION_SUPPORT_LIMITS lim;
   D3D12_VIDEO_ENCODER_PROFILE_H264 sp264 = D3D12_VIDEO_ENCODER_PROFILE_H264_MAIN;
   D3D12_VIDEO_ENCODER_PROFILE_HEVC sp265 = D3D12_VIDEO_ENCODER_PROFILE_HEVC_MAIN;
   D3D12_VIDEO_ENCODER_LEVELS_H264 sl264 = D3D12_VIDEO_ENCODER_LEVELS_H264_1;
   D3D12_VIDEO_ENCODER_LEVEL_TIER_CONSTRAINTS_HEVC sl265;
   D3D12_VIDEO_ENCODER_PICTURE_CONTROL_SUBREGIONS_LAYOUT_DATA_SLICES slices;

   memset(&sp, 0, sizeof(sp));
   memset(&cbr, 0, sizeof(cbr));
   memset(&lim, 0, sizeof(lim));
   memset(&sl265, 0, sizeof(sl265));
   memset(&slices, 0, sizeof(slices));
   cbr.TargetBitRate = 4000000u;
   g264.GOPLength = 60;
   g264.PPicturePeriod = 1;
   g264.pic_order_cnt_type = 2;
   g264.log2_max_frame_num_minus4 = 4;
   g264.log2_max_pic_order_cnt_lsb_minus4 = 5;
   g265.GOPLength = 60;
   g265.PPicturePeriod = 1;
   g265.log2_max_pic_order_cnt_lsb_minus4 = 4;
   res.Width = 1920;
   res.Height = 1080;
   sp.NodeIndex = 0;
   sp.Codec = q->s->codec;
   sp.InputFormat = DXGI_FORMAT_NV12;
   if (q->s->codec == D3D12_VIDEO_ENCODER_CODEC_H264) {
      memset(&q->cfg264, 0, sizeof(q->cfg264));
      sp.CodecConfiguration.DataSize = (UINT)sizeof(q->cfg264);
      sp.CodecConfiguration.pH264Config = &q->cfg264;
      sp.CodecGopSequence.DataSize = (UINT)sizeof(g264);
      sp.CodecGopSequence.pH264GroupOfPictures = &g264;
      sp.SuggestedProfile.DataSize = (UINT)sizeof(sp264);
      sp.SuggestedProfile.pH264Profile = &sp264;
      sp.SuggestedLevel.DataSize = (UINT)sizeof(sl264);
      sp.SuggestedLevel.pH264LevelSetting = &sl264;
      sp.SubregionFrameEncodingData.pSlicesPartition_H264 = &slices;
   } else {
      sp.CodecConfiguration.DataSize = (UINT)sizeof(q->cfg265);
      sp.CodecConfiguration.pHEVCConfig = &q->cfg265;
      sp.CodecGopSequence.DataSize = (UINT)sizeof(g265);
      sp.CodecGopSequence.pHEVCGroupOfPictures = &g265;
      sp.SuggestedProfile.DataSize = (UINT)sizeof(sp265);
      sp.SuggestedProfile.pHEVCProfile = &sp265;
      sp.SuggestedLevel.DataSize = (UINT)sizeof(sl265);
      sp.SuggestedLevel.pHEVCLevelSetting = &sl265;
      sp.SubregionFrameEncodingData.pSlicesPartition_HEVC = &slices;
   }
   sp.SubregionFrameEncodingData.DataSize = (UINT)sizeof(slices);
   sp.RateControl.Mode = D3D12_VIDEO_ENCODER_RATE_CONTROL_MODE_CBR;
   sp.RateControl.Flags = D3D12_VIDEO_ENCODER_RATE_CONTROL_FLAG_NONE;
   sp.RateControl.ConfigParams.DataSize = (UINT)sizeof(cbr);
   sp.RateControl.ConfigParams.pConfiguration_CBR = &cbr;
   sp.RateControl.TargetFrameRate.Numerator = 30;
   sp.RateControl.TargetFrameRate.Denominator = 1;
   sp.IntraRefresh = D3D12_VIDEO_ENCODER_INTRA_REFRESH_MODE_NONE;
   sp.SubregionFrameEncoding = D3D12_VIDEO_ENCODER_FRAME_SUBREGION_LAYOUT_MODE_FULL_FRAME;
   sp.ResolutionsListCount = 1;
   sp.pResolutionList = &res;
   sp.MaxReferenceFramesInDPB = 1;
   sp.pResolutionDependentSupport = &lim;
   r->hr_sup = d12v_caps(q->c, D3D12_FEATURE_VIDEO_ENCODER_SUPPORT1, &sp, sizeof(sp));
   r->sup_validation = (UINT)sp.ValidationFlags;
   r->sup_flags = (UINT)sp.SupportFlags;
   r->sug_profile = q->s->codec == D3D12_VIDEO_ENCODER_CODEC_H264 ? (UINT)sp264 : (UINT)sp265;
   r->sug_level = q->s->codec == D3D12_VIDEO_ENCODER_CODEC_H264 ? (UINT)sl264 : (UINT)sl265.Level;
   r->sug_tier = q->s->codec == D3D12_VIDEO_ENCODER_CODEC_H264 ? 0u : (UINT)sl265.Tier;
   r->max_qvs = sp.MaxQualityVsSpeed;
   r->lim = lim;
   d12v_eq_line(q, "ENCODER_SUPPORT1 codec=%s profile=%s size=1920x1080 rc=CBR bitrate=4000000 fps=30/1 gop=60 "
                   "p_period=1 layout=FULL_FRAME hr=0x%08lx support=0x%x validation=0x%x suggested_profile=%u "
                   "suggested_level=%u suggested_tier=%u max_subregions=%u subregion_block=%u qpmap_block=%u "
                   "max_ir_frames=%u max_quality_vs_speed=%u",
                d12v_eq_codec(q), d12v_eq_profile(q), (unsigned long)r->hr_sup, r->sup_flags, r->sup_validation,
                r->sug_profile, r->sug_level, r->sug_tier, lim.MaxSubregionsNumber, lim.SubregionBlockPixelsSize,
                lim.QPMapRegionPixelsSize, lim.MaxIntraRefreshFrameDuration, r->max_qvs);
}

/* ENCODER_INPUT_FORMAT：NV12 与 P010 */
static void
d12v_eq_input(D12V_ENC_Q *q)
{
   static const DXGI_FORMAT fmts[2] = { DXGI_FORMAT_NV12, DXGI_FORMAT_P010 };

   for (unsigned k = 0; k < 2u; k++) {
      D3D12_FEATURE_DATA_VIDEO_ENCODER_INPUT_FORMAT f;

      memset(&f, 0, sizeof(f));
      f.Codec = q->s->codec;
      f.Profile = q->prof;
      f.Format = fmts[k];
      q->r->hr_in[k] = d12v_caps(q->c, D3D12_FEATURE_VIDEO_ENCODER_INPUT_FORMAT, &f, sizeof(f));
      q->r->in[k] = f.IsSupported;
      d12v_eq_line(q, "ENCODER_INPUT_FORMAT codec=%s profile=%s format=%s hr=0x%08lx supported=%d", d12v_eq_codec(q),
                   d12v_eq_profile(q), k ? "P010" : "NV12", (unsigned long)q->r->hr_in[k], f.IsSupported ? 1 : 0);
   }
}

static void
d12v_eq_resource_requirements(D12V_ENC_Q *q)
{
   D12V_ENC_REC *r = q->r;
   D3D12_FEATURE_DATA_VIDEO_ENCODER_RESOURCE_REQUIREMENTS rr;

   memset(&rr, 0, sizeof(rr));
   rr.Codec = q->s->codec;
   rr.Profile = q->prof;
   rr.InputFormat = DXGI_FORMAT_NV12;
   rr.PictureTargetResolution.Width = 1920;
   rr.PictureTargetResolution.Height = 1080;
   r->hr_rr = d12v_caps(q->c, D3D12_FEATURE_VIDEO_ENCODER_RESOURCE_REQUIREMENTS, &rr, sizeof(rr));
   r->rr = rr.IsSupported;
   r->bs_align = rr.CompressedBitstreamBufferAccessAlignment;
   r->md_align = rr.EncoderMetadataBufferAccessAlignment;
   r->md_size = rr.MaxEncoderOutputMetadataBufferSize;
   d12v_eq_line(q, "ENCODER_RESOURCE_REQUIREMENTS codec=%s profile=%s format=NV12 size=1920x1080 hr=0x%08lx supported=%d "
                   "bitstream_align=%u metadata_align=%u max_metadata=%u",
                d12v_eq_codec(q), d12v_eq_profile(q), (unsigned long)r->hr_rr, r->rr ? 1 : 0, r->bs_align, r->md_align,
                r->md_size);
}

/* 序列末尾的另查几项（见本节开头） */
static void
d12v_eq_extras(D12V_ENC_Q *q)
{
   D12V_ENC_REC *r = q->r;
   D3D12_VIDEO_ENCODER_PICTURE_RESOLUTION_DESC res;

   d12v_eq_layouts(q, 4u, 1u);
   for (unsigned k = 0; k < 2u; k++) {
      D3D12_FEATURE_DATA_VIDEO_ENCODER_INTRA_REFRESH_MODE ir;

      memset(&ir, 0, sizeof(ir));
      ir.Codec = q->s->codec;
      ir.Profile = q->prof;
      ir.Level = q->lmax;
      ir.IntraRefreshMode = k ? D3D12_VIDEO_ENCODER_INTRA_REFRESH_MODE_ROW_BASED : D3D12_VIDEO_ENCODER_INTRA_REFRESH_MODE_NONE;
      r->hr_ir[k] = d12v_caps(q->c, D3D12_FEATURE_VIDEO_ENCODER_INTRA_REFRESH_MODE, &ir, sizeof(ir));
      r->ir[k] = ir.IsSupported;
      d12v_eq_line(q, "ENCODER_INTRA_REFRESH_MODE codec=%s profile=%s mode=%s hr=0x%08lx supported=%d", d12v_eq_codec(q),
                   d12v_eq_profile(q), k ? "ROW_BASED" : "NONE", (unsigned long)r->hr_ir[k], ir.IsSupported ? 1 : 0);
   }
   {
      D3D12_FEATURE_DATA_VIDEO_ENCODER_HEAP_SIZE hs;

      memset(&hs, 0, sizeof(hs));
      res.Width = 1920;
      res.Height = 1080;
      hs.HeapDesc.NodeMask = 0;
      hs.HeapDesc.Flags = D3D12_VIDEO_ENCODER_HEAP_FLAG_NONE;
      hs.HeapDesc.EncodeCodec = q->s->codec;
      hs.HeapDesc.EncodeProfile = q->prof;
      hs.HeapDesc.EncodeLevel = q->lmax;
      hs.HeapDesc.ResolutionsListCount = 1;
      hs.HeapDesc.pResolutionList = &res;
      r->hr_heap = d12v_caps(q->c, D3D12_FEATURE_VIDEO_ENCODER_HEAP_SIZE, &hs, sizeof(hs));
      r->heap = hs.IsSupported;
      r->heap_l0 = hs.MemoryPoolL0Size;
      r->heap_l1 = hs.MemoryPoolL1Size;
      d12v_eq_line(q, "ENCODER_HEAP_SIZE codec=%s profile=%s level=max size=1920x1080 hr=0x%08lx supported=%d l0=%llu l1=%llu",
                   d12v_eq_codec(q), d12v_eq_profile(q), (unsigned long)r->hr_heap, r->heap ? 1 : 0,
                   (unsigned long long)r->heap_l0, (unsigned long long)r->heap_l1);
   }
   if (!q->s->codec_extras)
      return;
   for (unsigned k = 0; k < 5u; k++) {
      D3D12_FEATURE_DATA_VIDEO_ENCODER_RATE_CONTROL_MODE rm;

      memset(&rm, 0, sizeof(rm));
      rm.Codec = q->s->codec;
      rm.RateControlMode = (D3D12_VIDEO_ENCODER_RATE_CONTROL_MODE)k;
      r->hr_rc[k] = d12v_caps(q->c, D3D12_FEATURE_VIDEO_ENCODER_RATE_CONTROL_MODE, &rm, sizeof(rm));
      r->rc[k] = rm.IsSupported;
      d12v_eq_line(q, "ENCODER_RATE_CONTROL_MODE codec=%s mode=%s hr=0x%08lx supported=%d", d12v_eq_codec(q),
                   d12v_rc_names[k], (unsigned long)r->hr_rc[k], rm.IsSupported ? 1 : 0);
   }
   {
      D3D12_VIDEO_ENCODER_PROFILE_H264 b264 = (D3D12_VIDEO_ENCODER_PROFILE_H264)q->s->bad_profile;
      D3D12_VIDEO_ENCODER_PROFILE_HEVC b265 = (D3D12_VIDEO_ENCODER_PROFILE_HEVC)q->s->bad_profile;
      D3D12_VIDEO_ENCODER_LEVELS_H264 bl264[2];
      D3D12_VIDEO_ENCODER_LEVEL_TIER_CONSTRAINTS_HEVC bl265[2];
      D3D12_VIDEO_ENCODER_PROFILE_DESC bp;
      D3D12_VIDEO_ENCODER_LEVEL_SETTING bmin, bmax;

      memset(bl264, 0, sizeof(bl264));
      memset(bl265, 0, sizeof(bl265));
      if (q->s->codec == D3D12_VIDEO_ENCODER_CODEC_H264) {
         bp.DataSize = (UINT)sizeof(b264);
         bp.pH264Profile = &b264;
         bmin.DataSize = bmax.DataSize = (UINT)sizeof(bl264[0]);
         bmin.pH264LevelSetting = &bl264[0];
         bmax.pH264LevelSetting = &bl264[1];
      } else {
         bp.DataSize = (UINT)sizeof(b265);
         bp.pHEVCProfile = &b265;
         bmin.DataSize = bmax.DataSize = (UINT)sizeof(bl265[0]);
         bmin.pHEVCLevelSetting = &bl265[0];
         bmax.pHEVCLevelSetting = &bl265[1];
      }
      r->hr_bad = d12v_eq_profile_level(q, &bp, &bmin, &bmax, &r->bad);
      d12v_eq_line(q, "ENCODER_PROFILE_LEVEL codec=%s profile=%s hr=0x%08lx supported=%d", d12v_eq_codec(q),
                   d12v_pure_enc_profile_name((unsigned)q->s->codec, q->s->bad_profile), (unsigned long)r->hr_bad,
                   r->bad ? 1 : 0);
   }
   if (q->s->codec == D3D12_VIDEO_ENCODER_CODEC_HEVC) {
      D3D12_FEATURE_DATA_VIDEO_ENCODER_CODEC cd;

      memset(&cd, 0, sizeof(cd));
      cd.Codec = D3D12_VIDEO_ENCODER_CODEC_AV1;
      r->hr_av1 = d12v_caps(q->c, D3D12_FEATURE_VIDEO_ENCODER_CODEC, &cd, sizeof(cd));
      r->av1 = cd.IsSupported;
      d12v_eq_line(q, "ENCODER_CODEC codec=AV1 hr=0x%08lx supported=%d", (unsigned long)r->hr_av1, r->av1 ? 1 : 0);
   }
}

/* 一条查询序列：结果写进 *r（先整体清零）；print 为 1 时每次查询打一行明细 */
static void
d12v_enc_sequence(D12V_CTX *c, const D12V_ENC_SEQ *s, int print, D12V_ENC_REC *r)
{
   D12V_ENC_Q q;
   D3D12_FEATURE_DATA_VIDEO_ENCODER_CODEC cd;
   const int h264 = s->codec == D3D12_VIDEO_ENCODER_CODEC_H264;

   memset(r, 0, sizeof(*r));
   memset(&q, 0, sizeof(q));
   r->chosen = -1;
   q.c = c;
   q.s = s;
   q.print = print;
   q.r = r;
   q.p264 = (D3D12_VIDEO_ENCODER_PROFILE_H264)s->profile;
   q.p265 = (D3D12_VIDEO_ENCODER_PROFILE_HEVC)s->profile;
   if (h264) {
      q.prof.DataSize = (UINT)sizeof(q.p264);
      q.prof.pH264Profile = &q.p264;
      q.lmin.DataSize = q.lmax.DataSize = (UINT)sizeof(q.lv264[0]);
      q.lmin.pH264LevelSetting = &q.lv264[0];
      q.lmax.pH264LevelSetting = &q.lv264[1];
   } else {
      q.prof.DataSize = (UINT)sizeof(q.p265);
      q.prof.pHEVCProfile = &q.p265;
      q.lmin.DataSize = q.lmax.DataSize = (UINT)sizeof(q.lv265[0]);
      q.lmin.pHEVCLevelSetting = &q.lv265[0];
      q.lmax.pHEVCLevelSetting = &q.lv265[1];
   }

   memset(&cd, 0, sizeof(cd));
   cd.Codec = s->codec;
   r->hr_codec = d12v_caps(c, D3D12_FEATURE_VIDEO_ENCODER_CODEC, &cd, sizeof(cd));
   r->codec = cd.IsSupported;
   d12v_eq_line(&q, "ENCODER_CODEC codec=%s hr=0x%08lx supported=%d", d12v_eq_codec(&q), (unsigned long)r->hr_codec,
                r->codec ? 1 : 0);
   if (FAILED(r->hr_codec) || !r->codec) {
      r->stop = 1;
      return;
   }
   r->hr_pl = d12v_eq_profile_level(&q, &q.prof, &q.lmin, &q.lmax, &r->pl);
   r->min_level = h264 ? (UINT)q.lv264[0] : (UINT)q.lv265[0].Level;
   r->max_level = h264 ? (UINT)q.lv264[1] : (UINT)q.lv265[1].Level;
   r->min_tier = h264 ? 0u : (UINT)q.lv265[0].Tier;
   r->max_tier = h264 ? 0u : (UINT)q.lv265[1].Tier;
   d12v_eq_line(&q, "ENCODER_PROFILE_LEVEL codec=%s profile=%s hr=0x%08lx supported=%d min_level=%u(idc %u) "
                    "max_level=%u(idc %u) min_tier=%u max_tier=%u",
                d12v_eq_codec(&q), d12v_eq_profile(&q), (unsigned long)r->hr_pl, r->pl ? 1 : 0, r->min_level,
                h264 ? d12v_pure_h264_level_idc(r->min_level) : d12v_pure_hevc_level_idc(r->min_level), r->max_level,
                h264 ? d12v_pure_h264_level_idc(r->max_level) : d12v_pure_hevc_level_idc(r->max_level), r->min_tier,
                r->max_tier);
   if (FAILED(r->hr_pl) || !r->pl) {
      r->stop = 2;
      return;
   }
   if (h264) {
      d12v_eq_resolution(&q);
      d12v_eq_layouts(&q, 0u, 4u);
      d12v_eq_support1(&q);
      d12v_eq_picture_control(&q);
      d12v_eq_config(&q);
   } else {
      d12v_eq_layouts(&q, 0u, 4u);
      d12v_eq_picture_control(&q);
      if (!d12v_eq_config(&q)) {
         r->stop = 3;
         return;
      }
      d12v_eq_resolution(&q);
      d12v_eq_support1(&q);
   }
   d12v_eq_input(&q);
   d12v_eq_resource_requirements(&q);
   d12v_eq_extras(&q);
}

/* 2 的幂（0 不算） */
static int
d12v_pow2(UINT v)
{
   return v != 0u && (v & (v - 1u)) == 0u;
}

/* 显卡不收探针给的这组入参（查询成功但回答不支持，或返回表示"不支持"的错误码）：按"某一步被拒"判，
 * 本驱动的适配器上 FAIL（step=<查询名>），别家显卡上 SKIP reason=<查询名>，与 -venc 的
 * reason=encoder_support 同一口径。查询返回其它失败码时是查询本身出错，两层都判 FAIL。
 * detail 写 codec/profile 与读数。 */
#if defined(__clang__) || defined(__GNUC__)
__attribute__((format(__printf__, 4, 5)))
#endif
static void
d12v_enc_refused(D12V_CTX *c, const char *query, HRESULT hr, const char *fmt, ...)
{
   char buf[300];
   va_list ap;

   va_start(ap, fmt);
   vsnprintf(buf, sizeof(buf), fmt, ap);
   va_end(ap);
   if (FAILED(hr) && !d12v_pure_hr_unsupported(hr))
      d12v_fail(c, "%s %s hr=0x%08lx", query, buf, (unsigned long)hr);
   else if (c->own)
      d12v_fail(c, "step=%s %s hr=0x%08lx", query, buf, (unsigned long)hr);
   else
      d12v_skip(c, "reason=%s %s hr=0x%08lx", query, buf, (unsigned long)hr);
}

/* 编码配置的各组都没有支持时，交给 d12v_enc_refused 的 hr：第一组返回非"不支持"失败码的，
 * 没有时第一组返回失败码的，都没有时 S_OK */
static HRESULT
d12v_enc_config_hr(const D12V_ENC_REC *r, unsigned sets)
{
   HRESULT hr = S_OK;

   for (unsigned k = 0; k < sets; k++) {
      if (FAILED(r->hr_cfg[k]) && !d12v_pure_hr_unsupported(r->hr_cfg[k]))
         return r->hr_cfg[k];
      if (FAILED(r->hr_cfg[k]) && SUCCEEDED(hr))
         hr = r->hr_cfg[k];
   }
   return hr;
}

/* 一条序列的判定（序列已按 print=1 跑过一次）。通用项：走过的每次查询 S_OK（序列末尾另查的几项
 * 也收表示"不支持"的错误码）、OUTPUT_RESOLUTION 支持且最大分辨率不小于 1920×1080、ENCODER_SUPPORT1
 * 给 GENERAL_SUPPORT_OK 且 ValidationFlags 为 0、PICTURE_CONTROL 支持且 MaxDPBCapacity 与
 * MaxL0ReferencesForP 不小于 1（mesa 与上游 MFT 缺这些就不报编码）、编码配置有一组支持、NV12 输入
 * 支持、RESOURCE_REQUIREMENTS 支持。其中编码配置没有一组支持、OUTPUT_RESOLUTION 不支持、
 * ENCODER_SUPPORT1 没有 GENERAL_SUPPORT_OK、NV12 输入不支持、RESOURCE_REQUIREMENTS 不支持是显卡
 * 不收探针的入参，按 d12v_enc_refused 判。本驱动的取值按 d12v_enc_own 逐项核。 */
static void
d12v_enc_judge(D12V_CTX *c, const D12V_ENC_SEQ *s, const D12V_ENC_REC *r)
{
   const int h264 = s->codec == D3D12_VIDEO_ENCODER_CODEC_H264;
   const D12V_ENC_OWN *o = &d12v_enc_own[h264 ? 0 : 1];
   const char *cn = d12v_pure_enc_codec_name((unsigned)s->codec);
   const char *pn = d12v_pure_enc_profile_name((unsigned)s->codec, s->profile);
   const int qp_maps = (r->sup_flags & D3D12_VIDEO_ENCODER_SUPPORT_FLAG_RATE_CONTROL_DELTA_QP_AVAILABLE) != 0u;

   if (FAILED(r->hr_pl)) {
      d12v_fail(c, "ENCODER_PROFILE_LEVEL %s/%s hr=0x%08lx", cn, pn, (unsigned long)r->hr_pl);
      return;
   }
   if (!r->pl) {
      /* 别家显卡可以不支持某个 profile；本驱动 H.264 MAIN、HIGH 与 HEVC MAIN 都要支持 */
      if (c->own)
         d12v_fail(c, "driver_value ENCODER_PROFILE_LEVEL %s/%s supported=0 want=1", cn, pn);
      else
         d12v_skip(c, "reason=profile_unsupported codec=%s profile=%s", cn, pn);
      return;
   }
   d12v_own(c, r->min_level == o->min_level && r->max_level == o->max_level, "%s/%s level=%u..%u want=%u..%u", cn, pn,
            r->min_level, r->max_level, o->min_level, o->max_level);
   if (!h264)
      d12v_own(c, r->max_tier == (UINT)D3D12_VIDEO_ENCODER_TIER_HEVC_MAIN, "%s/%s max_tier=%u want=MAIN", cn, pn,
               r->max_tier);

   if (r->stop == 3) {
      d12v_enc_refused(c, "ENCODER_CODEC_CONFIGURATION_SUPPORT", d12v_enc_config_hr(r, D12V_HEVC_SETS),
                       "%s/%s no set of %u supported", cn, pn, (unsigned)D12V_HEVC_SETS);
      return;
   }
   /* 走过的 mesa 一串查询都须 S_OK */
   if (FAILED(r->hr_ratios) || (FAILED(r->hr_res) && !d12v_pure_hr_unsupported(r->hr_res)))
      d12v_fail(c, "ENCODER_OUTPUT_RESOLUTION %s ratios hr=0x%08lx resolution hr=0x%08lx", cn,
                (unsigned long)r->hr_ratios, (unsigned long)r->hr_res);
   else if (FAILED(r->hr_res) || !r->res)
      d12v_enc_refused(c, "ENCODER_OUTPUT_RESOLUTION", r->hr_res, "%s supported=%d", cn, r->res ? 1 : 0);
   else if (r->max_w < 1920u || r->max_h < 1080u)
      d12v_fail(c, "ENCODER_OUTPUT_RESOLUTION %s supported=%d max=%ux%u want>=1920x1080", cn, r->res ? 1 : 0, r->max_w,
                r->max_h);
   for (unsigned k = 0; k < 5u; k++)
      if (FAILED(r->hr_layout[k]))
         d12v_fail(c, "ENCODER_FRAME_SUBREGION_LAYOUT_MODE %s/%s mode=%s hr=0x%08lx", cn, pn, d12v_layout_names[k],
                   (unsigned long)r->hr_layout[k]);
   if (FAILED(r->hr_sup) || !(r->sup_flags & D3D12_VIDEO_ENCODER_SUPPORT_FLAG_GENERAL_SUPPORT_OK))
      d12v_enc_refused(c, "ENCODER_SUPPORT1", r->hr_sup, "%s/%s support=0x%x validation=0x%x", cn, pn, r->sup_flags,
                       r->sup_validation);
   else if (r->sup_validation != 0u)
      d12v_fail(c, "ENCODER_SUPPORT1 %s/%s support=0x%x validation=0x%x want GENERAL_SUPPORT_OK and 0", cn, pn,
                r->sup_flags, r->sup_validation);
   if (FAILED(r->hr_pic) || !r->pic)
      d12v_fail(c, "ENCODER_CODEC_PICTURE_CONTROL_SUPPORT %s/%s hr=0x%08lx supported=%d", cn, pn, (unsigned long)r->hr_pic,
                r->pic ? 1 : 0);
   else if (r->dpb < 1u || r->l0_p < 1u)
      d12v_fail(c, "ENCODER_CODEC_PICTURE_CONTROL_SUPPORT %s/%s dpb=%u l0_p=%u want>=1", cn, pn, r->dpb, r->l0_p);
   /* 没有一组支持且这一组返回表示"不支持"的码时，由下面的 d12v_enc_refused 判 */
   for (unsigned k = 0; k < (h264 ? 1u : (unsigned)D12V_HEVC_SETS); k++)
      if (FAILED(r->hr_cfg[k]) && !(r->chosen < 0 && d12v_pure_hr_unsupported(r->hr_cfg[k])))
         d12v_fail(c, "ENCODER_CODEC_CONFIGURATION_SUPPORT %s/%s set=%u hr=0x%08lx", cn, pn, k,
                   (unsigned long)r->hr_cfg[k]);
   if (r->chosen < 0)
      d12v_enc_refused(c, "ENCODER_CODEC_CONFIGURATION_SUPPORT", d12v_enc_config_hr(r, h264 ? 1u : (unsigned)D12V_HEVC_SETS),
                       "%s/%s supported=0", cn, pn);
   if (FAILED(r->hr_in[0]) || !r->in[0])
      d12v_enc_refused(c, "ENCODER_INPUT_FORMAT", r->hr_in[0], "%s/%s NV12 supported=%d", cn, pn, r->in[0] ? 1 : 0);
   if (FAILED(r->hr_rr) || !r->rr)
      d12v_enc_refused(c, "ENCODER_RESOURCE_REQUIREMENTS", r->hr_rr, "%s/%s supported=%d", cn, pn, r->rr ? 1 : 0);
   /* 序列末尾另查的几项：查询须给出回答 */
   if (FAILED(r->hr_in[1]) && !d12v_pure_hr_unsupported(r->hr_in[1]))
      d12v_fail(c, "ENCODER_INPUT_FORMAT %s/%s P010 hr=0x%08lx", cn, pn, (unsigned long)r->hr_in[1]);
   for (unsigned k = 0; k < 2u; k++)
      if (FAILED(r->hr_ir[k]) && !d12v_pure_hr_unsupported(r->hr_ir[k]))
         d12v_fail(c, "ENCODER_INTRA_REFRESH_MODE %s/%s mode=%u hr=0x%08lx", cn, pn, k, (unsigned long)r->hr_ir[k]);
   if (FAILED(r->hr_heap) && !d12v_pure_hr_unsupported(r->hr_heap))
      d12v_fail(c, "ENCODER_HEAP_SIZE %s/%s hr=0x%08lx", cn, pn, (unsigned long)r->hr_heap);
   if (s->codec_extras) {
      for (unsigned k = 0; k < 5u; k++)
         if (FAILED(r->hr_rc[k]) && !d12v_pure_hr_unsupported(r->hr_rc[k]))
            d12v_fail(c, "ENCODER_RATE_CONTROL_MODE %s mode=%s hr=0x%08lx", cn, d12v_rc_names[k], (unsigned long)r->hr_rc[k]);
      if (FAILED(r->hr_bad) && !d12v_pure_hr_unsupported(r->hr_bad))
         d12v_fail(c, "ENCODER_PROFILE_LEVEL %s/%s hr=0x%08lx", cn,
                   d12v_pure_enc_profile_name((unsigned)s->codec, s->bad_profile), (unsigned long)r->hr_bad);
      if (!h264 && FAILED(r->hr_av1) && !d12v_pure_hr_unsupported(r->hr_av1))
         d12v_fail(c, "ENCODER_CODEC AV1 hr=0x%08lx", (unsigned long)r->hr_av1);
   }

   /* 本驱动的取值。QP 图报不报随设备启用的视频特性版本（不低于 41 时报；D3D12 视频接口的
    * 参考的第 36、41 类）：报时 ENCODER_SUPPORT1 置 RATE_CONTROL_DELTA_QP_AVAILABLE、
    * QPMapRegionPixelsSize 为表中的块边长、第 36 类收 ABSOLUTE_QP_MAP；不报时三者都为 0。
    * 版本探针读不到，按支持位判其余两项与它一致。 */
   d12v_own(c, r->ratios == 0u, "%s ratios=%u want=0", cn, r->ratios);
   d12v_own(c, r->min_w == o->min_w && r->min_h == o->min_h && r->max_w == o->max_w && r->max_h == o->max_h &&
                  r->w_mult == o->w_mult && r->h_mult == o->h_mult,
            "%s resolution=%ux%u..%ux%u multiple=%u/%u want=%ux%u..%ux%u %u/%u", cn, r->min_w, r->min_h, r->max_w,
            r->max_h, r->w_mult, r->h_mult, o->min_w, o->min_h, o->max_w, o->max_h, o->w_mult, o->h_mult);
   for (unsigned k = 0; k < 5u; k++)
      d12v_own(c, (r->layout[k] != 0) == (k == 4u), "%s/%s layout %s=%d want=%d", cn, pn, d12v_layout_names[k],
               r->layout[k] ? 1 : 0, k == 4u ? 1 : 0);
   d12v_own(c, !(r->sup_flags & D3D12_VIDEO_ENCODER_SUPPORT_FLAG_RECONSTRUCTED_FRAMES_REQUIRE_TEXTURE_ARRAYS),
            "%s/%s support=0x%x has RECONSTRUCTED_FRAMES_REQUIRE_TEXTURE_ARRAYS", cn, pn, r->sup_flags);
   d12v_own(c, r->lim.MaxSubregionsNumber == o->max_subregions && r->lim.SubregionBlockPixelsSize == o->subregion_block &&
                  r->lim.QPMapRegionPixelsSize == (qp_maps ? o->qpmap_block : 0u),
            "%s/%s max_subregions=%u subregion_block=%u qpmap_block=%u want=%u/%u/%u (qp maps %s)", cn, pn,
            r->lim.MaxSubregionsNumber, r->lim.SubregionBlockPixelsSize, r->lim.QPMapRegionPixelsSize, o->max_subregions,
            o->subregion_block, qp_maps ? o->qpmap_block : 0u, qp_maps ? "reported" : "not reported");
   d12v_own(c, r->sug_level == o->suggested_level, "%s/%s suggested_level=%u want=%u", cn, pn, r->sug_level,
            o->suggested_level);
   {
      unsigned want_dpb = o->dpb, want_ltr = o->ltr;

      d12v_pure_h264_ltr_caps(h264, g_vexpect[D12V_EXP_H264LTR], &want_dpb, &want_ltr);
      d12v_own(c, r->l0_p == o->l0_p && r->l1_b == o->l1_b && r->dpb == want_dpb && r->ltr == want_ltr,
               "%s/%s l0_p=%u l1_b=%u dpb=%u ltr=%u want=%u/%u/%u/%u", cn, pn, r->l0_p, r->l1_b, r->dpb, r->ltr, o->l0_p,
               o->l1_b, want_dpb, want_ltr);
   }
   if (h264) {
      const unsigned f = (unsigned)r->h264cfg.SupportFlags;
      const int high = s->profile == (unsigned)D3D12_VIDEO_ENCODER_PROFILE_H264_HIGH;
      const int t8 = (f & D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT_H264_FLAG_ADAPTIVE_8x8_TRANSFORM_ENCODING_SUPPORT) != 0;

      /* CABAC 两个 profile 都报；自适应 8×8 变换只属 High 档次 */
      d12v_own(c, (f & D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT_H264_FLAG_CABAC_ENCODING_SUPPORT) != 0 && t8 == high,
               "H264/%s config_flags=0x%x want CABAC%s", pn, f, high ? " and ADAPTIVE_8x8" : " without ADAPTIVE_8x8");
      d12v_own(c, (unsigned)r->h264cfg.DisableDeblockingFilterSupportedModes == 0x7u, "H264/%s deblocking_modes=0x%x want=0x7",
               pn, (unsigned)r->h264cfg.DisableDeblockingFilterSupportedModes);
   } else {
      d12v_own(c, r->chosen == 0, "HEVC/%s negotiated_set=%d want=0 (driver set)", pn, r->chosen);
   }
   d12v_own(c, r->in[1] == 0, "%s/%s input P010 supported=1 want=0", cn, pn);
   d12v_own(c, r->bs_align > 0u && d12v_pow2(r->bs_align) && r->md_align > 0u && d12v_pow2(r->md_align) && r->md_size > 0u,
            "%s/%s bitstream_align=%u metadata_align=%u max_metadata=%u want pow2/pow2/>0", cn, pn, r->bs_align,
            r->md_align, r->md_size);
   d12v_own(c, r->ir[0] != 0 && r->ir[1] == 0, "%s/%s intra_refresh none=%d row=%d want=1/0", cn, pn, r->ir[0] ? 1 : 0,
            r->ir[1] ? 1 : 0);
   d12v_own(c, SUCCEEDED(r->hr_heap) && r->heap && r->heap_l0 > 0u, "%s/%s heap hr=0x%08lx supported=%d l0=%llu want>0", cn,
            pn, (unsigned long)r->hr_heap, r->heap ? 1 : 0, (unsigned long long)r->heap_l0);
   if (s->codec_extras) {
      d12v_own(c, (r->rc[0] != 0) == qp_maps && r->rc[1] && r->rc[2] && r->rc[3] && !r->rc[4],
               "%s rc absolute_qp_map=%d cqp=%d cbr=%d vbr=%d qvbr=%d want=%d/1/1/1/0", cn, r->rc[0] ? 1 : 0,
               r->rc[1] ? 1 : 0, r->rc[2] ? 1 : 0, r->rc[3] ? 1 : 0, r->rc[4] ? 1 : 0, qp_maps);
      d12v_own(c, FAILED(r->hr_bad) || !r->bad, "%s/%s supported=1 want=0", cn,
               d12v_pure_enc_profile_name((unsigned)s->codec, s->bad_profile));
      if (!h264)
         d12v_own(c, FAILED(r->hr_av1) || !r->av1, "AV1 encode supported=1 want=0");
   }
}

/* 打印一条序列协商出的配置（回读用的编码组照它建编码器） */
static void
d12v_enc_negotiated(D12V_CTX *c, const D12V_ENC_SEQ *s, const D12V_ENC_REC *r)
{
   const char *cn = d12v_pure_enc_codec_name((unsigned)s->codec);
   const char *pn = d12v_pure_enc_profile_name((unsigned)s->codec, s->profile);

   if (s->codec == D3D12_VIDEO_ENCODER_CODEC_H264) {
      d12v_line(c, "negotiated codec=%s profile=%s config_flags=0x0 direct=DISABLED deblocking=0 level=%u..%u suggested_level=%u "
                   "support=0x%x subregion_block=%u",
                cn, pn, r->min_level, r->max_level, r->sug_level, r->sup_flags, r->lim.SubregionBlockPixelsSize);
   } else if (r->chosen >= 0) {
      const D3D12_VIDEO_ENCODER_CODEC_CONFIGURATION_SUPPORT_HEVC *h = &r->hevccfg[r->chosen];

      d12v_line(c, "negotiated codec=%s profile=%s set=%d cu=%u..%u tu=%u..%u depth=%u/%u set_flags=0x%x level=%u..%u "
                   "suggested_level=%u support=0x%x subregion_block=%u",
                cn, pn, r->chosen, 8u << (unsigned)h->MinLumaCodingUnitSize, 8u << (unsigned)h->MaxLumaCodingUnitSize,
                4u << (unsigned)h->MinLumaTransformUnitSize, 4u << (unsigned)h->MaxLumaTransformUnitSize,
                (unsigned)h->max_transform_hierarchy_depth_inter, (unsigned)h->max_transform_hierarchy_depth_intra,
                (unsigned)h->SupportFlags, r->min_level, r->max_level, r->sug_level, r->sup_flags,
                r->lim.SubregionBlockPixelsSize);
   } else {
      d12v_line(c, "negotiated codec=%s profile=%s none", cn, pn);
   }
}

/* vcaps_encode_h264 与 vcaps_encode_hevc 共用：区域与 -expect-* 的判定，再逐条序列判 */
static void
d12v_vcaps_encode(D12V_CTX *c, const D12V_ENC_SEQ *seqs, unsigned nseq, int expect_idx)
{
   const int expect = g_vexpect[expect_idx];
   const char *cn = d12v_pure_enc_codec_name((unsigned)seqs[0].codec);

   if (!c->area.VideoEncodeSupport) {
      d12v_line(c, "skipped area_encode=0 area_hr=0x%08lx", (unsigned long)c->area_hr);
      /* 本驱动上给了 off：编码区域为假即与开关一致，判 PASS（与"区域为真、codec 没报出"一支相同） */
      if (c->own && expect == 1)
         d12v_own(c, 0, "area encode=0 want=1 (%s on)", g_vexpect_names[expect_idx]);
      else if (!(c->own && expect == 0))
         d12v_skip(c, "reason=encode_area area_hr=0x%08lx", (unsigned long)c->area_hr);
      return;
   }
   for (unsigned i = 0; i < nseq; i++) {
      D12V_ENC_REC r;

      d12v_enc_sequence(c, &seqs[i], 1, &r);
      if (FAILED(r.hr_codec)) {
         d12v_fail(c, "ENCODER_CODEC %s hr=0x%08lx", cn, (unsigned long)r.hr_codec);
         return;
      }
      if (c->own) {
         const D12V_JUDGE j = d12v_pure_expect(r.codec != 0, expect);

         d12v_line(c, "codec=%s reported=%d expect=%s judge=%s", cn, r.codec ? 1 : 0, d12v_expect_text(expect),
                   d12v_pure_judge_name(j));
         if (j == D12V_JUDGE_FAIL) {
            d12v_own(c, 0, "codec=%s reported=%d expect=%s", cn, r.codec ? 1 : 0, d12v_expect_text(expect));
            return;
         }
      }
      if (!r.codec) {
         /* 本驱动上 -expect 为 off 时没报出就是通过；没给开关或别家显卡时无从核对 */
         if (!(c->own && expect == 0))
            d12v_skip(c, "reason=codec_unsupported codec=%s", cn);
         return;
      }
      d12v_enc_judge(c, &seqs[i], &r);
      d12v_enc_negotiated(c, &seqs[i], &r);
   }
}

static void
d12v_vcaps_encode_h264(D12V_CTX *c)
{
   d12v_vcaps_encode(c, d12v_seq_h264, 2u, D12V_EXP_H264E);
}

static void
d12v_vcaps_encode_hevc(D12V_CTX *c)
{
   d12v_vcaps_encode(c, d12v_seq_hevc, 1u, D12V_EXP_HEVCE);
}

/* vcaps_repeat：H.264（MAIN、HIGH）与 HEVC 的查询序列各连查 35 次，每次的全部出参与第一次逐字节
 * 比较。上游 MFT 每次 get_video_param 都把整条序列重跑一遍，一次初始化约 35 次，回答须确定。 */
static void
d12v_vcaps_repeat(D12V_CTX *c)
{
   static const struct {
      const D12V_ENC_SEQ *seqs;
      unsigned n;
   } groups[2] = { { d12v_seq_h264, 2u }, { d12v_seq_hevc, 1u } };

   if (!c->area.VideoEncodeSupport) {
      d12v_line(c, "skipped area_encode=0 area_hr=0x%08lx", (unsigned long)c->area_hr);
      /* 本驱动上两个编码开关都给了 off：编码区域为假即与开关一致，判 PASS（同 vcaps_encode_*） */
      if (!(c->own && g_vexpect[D12V_EXP_H264E] == 0 && g_vexpect[D12V_EXP_HEVCE] == 0))
         d12v_skip(c, "reason=encode_area area_hr=0x%08lx", (unsigned long)c->area_hr);
      return;
   }
   for (unsigned g = 0; g < 2u; g++) {
      for (unsigned i = 0; i < groups[g].n; i++) {
         const D12V_ENC_SEQ *s = &groups[g].seqs[i];
         D12V_ENC_REC first, now;
         unsigned same = 1, bad_round = 0;
         size_t bad_byte = 0;

         d12v_enc_sequence(c, s, 0, &first);
         for (unsigned k = 1; k < D12V_REPEAT_ROUNDS; k++) {
            d12v_enc_sequence(c, s, 0, &now);
            if (memcmp(&first, &now, sizeof(first)) == 0) {
               same++;
            } else if (bad_round == 0) {
               const unsigned char *a = (const unsigned char *)&first, *b = (const unsigned char *)&now;

               bad_round = k + 1u;
               while (bad_byte < sizeof(first) && a[bad_byte] == b[bad_byte])
                  bad_byte++;
            }
         }
         d12v_line(c, "repeat codec=%s profile=%s rounds=%u identical=%u stop=%d first_diff_round=%u first_diff_byte=%zu",
                   d12v_pure_enc_codec_name((unsigned)s->codec), d12v_pure_enc_profile_name((unsigned)s->codec, s->profile),
                   (unsigned)D12V_REPEAT_ROUNDS, same, first.stop, bad_round, bad_byte);
         if (same != D12V_REPEAT_ROUNDS)
            d12v_fail(c, "repeat %s/%s identical=%u of %u first_diff_round=%u byte=%zu",
                      d12v_pure_enc_codec_name((unsigned)s->codec), d12v_pure_enc_profile_name((unsigned)s->codec, s->profile),
                      same, (unsigned)D12V_REPEAT_ROUNDS, bad_round, bad_byte);
      }
   }
}

/* -vcaps 的子测试，按运行次序 */
static const D12V_SUBTEST d12v_vcaps_tests[] = {
   { "vcaps_device", d12v_vcaps_device },
   { "vcaps_area", d12v_vcaps_area },
   { "vcaps_decode", d12v_vcaps_decode },
   { "vcaps_process", d12v_vcaps_process },
   { "vcaps_misc", d12v_vcaps_misc },
   { "vcaps_encode_h264", d12v_vcaps_encode_h264 },
   { "vcaps_encode_hevc", d12v_vcaps_encode_hevc },
   { "vcaps_repeat", d12v_vcaps_repeat },
};
static const D12V_GROUP d12v_vcaps_group = {
   "-vcaps", d12v_vcaps_tests, (unsigned)(sizeof(d12v_vcaps_tests) / sizeof(d12v_vcaps_tests[0])),
};

#endif /* D3D12PROBE_VCAPS_H */
