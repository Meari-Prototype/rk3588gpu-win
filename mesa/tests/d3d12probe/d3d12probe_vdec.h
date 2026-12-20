/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_vdec.h —— -vdec：D3D12 视频解码（模块文档 docs\video\testing\d3d12probe-video\）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：VID-TEST-D12V
 *
 * 本文件是 d3d12probe.c 的一部分，在 d3d12probe_video.h 之后被包含，不单独编译。全部离屏：
 * 解码输出读回比对，不建窗口，不在屏幕上绘制。
 *
 * 两部分：
 *   1. 公共解码路径（D12V_DEC 与 d12v_dec_*）：建解码器、解码器堆、输出与参考共用的纹理数组、
 *      解码队列、直接队列与码流缓冲；一帧 = 码流经上传缓冲拷进 DEFAULT 堆的码流缓冲（直接队列，
 *      等完）→ 解码列表上的屏障 → DecodeFrame → 屏障回 COMMON → 关列表、执行、等栅栏 → 读回
 *      输出层。-venc 的解码回读与 -vaux 的解码统计、谓词调同一份函数；要在 DecodeFrame 前后
 *      插命令的调用方把 d12v_dec_frame 拆成 d12v_dec_stage、d12v_dec_begin、d12v_dec_record、
 *      d12v_dec_end 四步自己调。
 *   2. -vdec 的八项：H.264（vdecprobe_vectors.h 的四段）、HEVC 8 位（两段）与 10 位（一段）、
 *      VP9 profile 0（两段）与 profile 2（一段）、AV1 8 位（六段）与 10 位（两段），以及
 *      vdec_offset（H.264 main 一段，每帧码流放在缓冲的非零对齐偏移 256 处）。
 *
 * 写法照参考：
 *   - 码流缓冲放 DEFAULT 堆、经上传缓冲拷入；解码列表上码流 COMMON → VIDEO_DECODE_READ，输出层
 *     的两个平面 COMMON → VIDEO_DECODE_WRITE，列表关闭之前转回 COMMON；帧参数按图像参数、
 *     片控制、量化矩阵的次序交（mesa-26.0.8\src\gallium\drivers\d3d12\d3d12_video_dec.cpp 的
 *     d3d12_video_decoder_end_frame）。
 *   - 参考帧表的写法照 D3D12TranslationLayer 的 VideoDecode.cpp 与 VideoReferenceDataManager.cpp：
 *     表的下标就是 DXVA 的表面号，每项给纹理与子资源号。本探针把每帧解进纹理数组里与 DXVA 表面号
 *     相同的那一层，参考帧表列出整个数组（第 i 项是数组的第 i 层的平面 0），参考层在解码时处于
 *     VIDEO_DECODE_READ。DXVA 的表面号即参考帧的标识："The DXVA RefFrameList and CurrPic indices
 *     are still used by the driver to store relevant data for each decoded frame"
 *     （ms-win32-medfound\desktop-src\medfound\direct3d-12-video-overview.md）。
 *   - DXVA 结构取 vdecprobe 的纯逻辑：H.264 由 vdecprobe_h264.h 从码流解析填写（d12v_h264_walk），
 *     HEVC 取向量头里预填的结构（由 vdecprobe_hevc.h 的主机侧填出，与 vdecprobe -d3d11dec 同一份），
 *     VP9 由 vdecprobe_vp9.h 的 Vpp9ParseHeader 与 Vpp9FrameBuild 填写，AV1 由 vdecprobe_av1dec.h
 *     纯逻辑段的 Vpda1Walk 填写。期望：H.264、HEVC、VP9 每帧对裁剪后的 Y 与 UV 平面依次算 CRC32
 *     （10 位按 P010 的 16 位小端字节），AV1 每个显示帧按 Y、U、V 可见区算 MD5（10 位按样值）。
 *
 * 判定（两层见 d3d12probe_video.h 文件头）：
 *   - 解出的帧与向量不同：通用项，所有适配器上判 FAIL，写段名、帧号、读数与期望。
 *   - profile 没有报出：本驱动按 -expect-*（VP9 没有开关，须报出）；别家显卡打 SKIP
 *     reason=profile_not_reported。
 *   - 某段的尺寸在 DECODE_SUPPORT 里不支持、或要求 REFERENCE_ONLY_ALLOCATIONS_REQUIRED：本驱动判 FAIL；
 *     别家显卡上只跳过这一段（明细行写 skip= 与读数），其余段照比，全部段都跳过时该项 SKIP。
 *   - 小尺寸段名单（d12v_vendor_small_segments）里的段：别家显卡上不建任何对象，打一行
 *     SKIP segment=<段名> reason=vendor_small_size_device_removed，其余段照比。
 *   - 胶片颗粒段名单（d12v_grain_segments）里的段：MD5 不符按本驱动的取值判（d12v_own）。
 *   - 建对象或某一步被拒：d12v_reject（本驱动 FAIL、别家显卡 SKIP，写哪一步与 hr），该项停在这一步。
 *   - 栅栏等待超时（d12v_dec_stage、d12v_dec_end 与读回）：两层都判 FAIL，该项停在这一步，设备在下一项前
 *     重建（d3d12probe_video.h 的 d12v_queue_wait_value）。
 */
#ifndef D3D12PROBE_VDEC_H
#define D3D12PROBE_VDEC_H

#define D12V_DEC_LAYERS_AVC 17u  /* H.264 与 HEVC：16 个参考加当前帧（HPHE_SURFACE_POOL） */
#define D12V_DEC_LAYERS_VPX 10u  /* VP9 与 AV1：八个参考槽、当前帧与一个余量（VPP9_MAX_SURFACES、VPA_SURFACE_POOL） */
#define D12V_DEC_MAX_LAYERS 17u
/* vdec_offset 的码流偏移：取 um\d3d12.h 定义的最小码流偏移对齐字节数，使码流不在缓冲起点且符合接口对齐要求 */
#define D12V_DEC_STREAM_OFFSET ((UINT)D3D12_VIDEO_DECODE_MIN_BITSTREAM_OFFSET_ALIGNMENT)
_Static_assert(D3D12_VIDEO_DECODE_MIN_BITSTREAM_OFFSET_ALIGNMENT == 256,
               "D3D12_VIDEO_DECODE_MIN_BITSTREAM_OFFSET_ALIGNMENT is 256");

/* ---- 公共解码路径 ------------------------------------------------------------- */

/* d12v_dec_open 的结果 */
#define D12V_DEC_OK 0          /* 全部建成 */
#define D12V_DEC_UNSUPPORTED 1 /* DECODE_SUPPORT 对这一组 (profile, 格式, 尺寸) 没有置 SUPPORTED */
#define D12V_DEC_REF_ONLY 2    /* DECODE_SUPPORT 要求 REFERENCE_ONLY_ALLOCATIONS_REQUIRED（本探针不按这种布局建） */
#define D12V_DEC_FAILED 3      /* 某一步失败：step、hr 写哪一步与返回值 */

/* 一个解码会话。输出与参考共用一块纹理数组，层号 = DXVA 表面号。 */
typedef struct D12V_DEC {
   ID3D12Device *dev;
   D3D12_VIDEO_DECODE_CONFIGURATION cfg;
   DXGI_FORMAT fmt;
   UINT width, height;  /* 解码尺寸（编码宽高） */
   UINT tex_width;      /* 纹理宽：按输出格式的色度下采样向上取整（d12v_pure_tex_size） */
   UINT tex_height;     /* 纹理高：同上取整，要求高度按 32 对齐时再向上取整到 32 的倍数 */
   UINT layers;         /* 数组层数，也是解码器堆的 MaxDecodePictureBufferCount */
   D3D12_FEATURE_DATA_VIDEO_DECODE_SUPPORT support; /* 打开时查到的 DECODE_SUPPORT */
   ID3D12VideoDecoder *dec;
   ID3D12VideoDecoderHeap *heap;
   D12V_TEX tex;
   D12V_LAYOUT lay;     /* 一层的读回布局（紧凑排列） */
   D12V_QUEUE dq;       /* 解码队列 */
   D12V_QUEUE cq;       /* 复制队列：码流拷贝与读回 */
   ID3D12Resource *stream; /* DEFAULT 堆的码流缓冲 */
   ID3D12Resource *upload; /* 上传缓冲，常驻映射 */
   unsigned char *upload_map;
   UINT64 stream_cap;   /* 两块缓冲的大小 */
   ID3D12Resource *ref_tex[D12V_DEC_MAX_LAYERS];
   UINT ref_sub[D12V_DEC_MAX_LAYERS];
   ID3D12VideoDecoderHeap *ref_heap[D12V_DEC_MAX_LAYERS];
   const char *step;    /* 第一次失败的一步；全成功时为 NULL */
   HRESULT hr;          /* 那一步的返回值 */
} D12V_DEC;

/* 一帧的输入：DXVA 的帧参数（图像参数必有，量化矩阵与片控制可为 NULL）、码流与输出层 */
typedef struct D12V_DEC_FRAME {
   const void *pic;
   UINT pic_bytes;
   const void *qm;
   UINT qm_bytes;
   const void *slices;
   UINT slice_bytes;
   const uint8_t *stream;
   UINT stream_bytes;
   UINT64 offset; /* 码流在码流缓冲里的偏移 */
   UINT layer;    /* 输出层 = 这一帧的 DXVA 表面号 */
} D12V_DEC_FRAME;

/* 记第一次失败的一步 */
static int
d12v_dec_step(D12V_DEC *d, const char *step, HRESULT hr)
{
   if (FAILED(hr) && d->step == NULL) {
      d->step = step;
      d->hr = hr;
   }
   return SUCCEEDED(hr);
}

/* 队列一步失败时，把队列记下的一步搬进会话 */
static void
d12v_dec_take_queue_step(D12V_DEC *d, const D12V_QUEUE *q, const char *fallback, HRESULT hr)
{
   d12v_dec_step(d, q->step != NULL ? q->step : fallback, FAILED(q->hr) ? q->hr : hr);
}

static void
d12v_dec_close(D12V_DEC *d)
{
   if (d->upload != NULL) {
      if (d->upload_map != NULL)
         d->upload->lpVtbl->Unmap(d->upload, 0, NULL);
      d->upload->lpVtbl->Release(d->upload);
   }
   if (d->stream != NULL)
      d->stream->lpVtbl->Release(d->stream);
   d12v_queue_close(&d->cq);
   d12v_queue_close(&d->dq);
   d12v_tex_release(&d->tex);
   if (d->heap != NULL)
      d->heap->lpVtbl->Release(d->heap);
   if (d->dec != NULL)
      d->dec->lpVtbl->Release(d->dec);
   d->upload = NULL;
   d->upload_map = NULL;
   d->stream = NULL;
   d->heap = NULL;
   d->dec = NULL;
}

/* 打开一个解码会话：查 DECODE_SUPPORT，建解码器、解码器堆（MaxDecodePictureBufferCount = layers）、
 * layers 层的纹理数组、解码队列、直接队列、码流缓冲与上传缓冲（各 stream_cap 字节）。
 * 返回 D12V_DEC_*；不论结果，调用方都以 d12v_dec_close 收尾。 */
static int
d12v_dec_open(D12V_CTX *c, const GUID *profile, DXGI_FORMAT fmt, UINT width, UINT height, UINT layers,
              UINT64 stream_cap, D12V_DEC *d)
{
   D3D12_VIDEO_DECODER_DESC dd;
   D3D12_VIDEO_DECODER_HEAP_DESC hd;
   HRESULT hr;

   memset(d, 0, sizeof(*d));
   d->dev = c->dev;
   d->fmt = fmt;
   d->width = width;
   d->height = height;
   d->layers = layers < D12V_DEC_MAX_LAYERS ? layers : D12V_DEC_MAX_LAYERS;
   d->stream_cap = stream_cap;
   d->cfg.DecodeProfile = *profile;
   d->cfg.BitstreamEncryption = D3D12_BITSTREAM_ENCRYPTION_TYPE_NONE;
   d->cfg.InterlaceType = D3D12_VIDEO_FRAME_CODED_INTERLACE_TYPE_NONE;

   d->support.NodeIndex = 0;
   d->support.Configuration = d->cfg;
   d->support.Width = width;
   d->support.Height = height;
   d->support.DecodeFormat = fmt;
   d->support.FrameRate.Numerator = 30;
   d->support.FrameRate.Denominator = 1;
   hr = c->vdev->lpVtbl->CheckFeatureSupport(c->vdev, D3D12_FEATURE_VIDEO_DECODE_SUPPORT, &d->support,
                                             (UINT)sizeof(d->support));
   if (!d12v_dec_step(d, "decode_support", hr))
      return D12V_DEC_FAILED;
   if (!(d->support.SupportFlags & D3D12_VIDEO_DECODE_SUPPORT_FLAG_SUPPORTED) ||
       d->support.DecodeTier == D3D12_VIDEO_DECODE_TIER_NOT_SUPPORTED)
      return D12V_DEC_UNSUPPORTED;
   if (d->support.ConfigurationFlags & D3D12_VIDEO_DECODE_CONFIGURATION_FLAG_REFERENCE_ONLY_ALLOCATIONS_REQUIRED)
      return D12V_DEC_REF_ONLY;
   d12v_pure_tex_size(fmt, width, height, &d->tex_width, &d->tex_height);
   if (d->support.ConfigurationFlags & D3D12_VIDEO_DECODE_CONFIGURATION_FLAG_HEIGHT_ALIGNMENT_MULTIPLE_32_REQUIRED)
      d->tex_height = (d->tex_height + 31u) & ~31u;

   memset(&dd, 0, sizeof(dd));
   dd.NodeMask = 0;
   dd.Configuration = d->cfg;
   if (!d12v_dec_step(d, "create_decoder",
                      c->vdev->lpVtbl->CreateVideoDecoder(c->vdev, &dd, &IID_ID3D12VideoDecoder, (void **)&d->dec)))
      return D12V_DEC_FAILED;
   memset(&hd, 0, sizeof(hd));
   hd.NodeMask = 0;
   hd.Configuration = d->cfg;
   hd.DecodeWidth = width;
   hd.DecodeHeight = height;
   hd.Format = fmt;
   hd.FrameRate.Numerator = 30;
   hd.FrameRate.Denominator = 1;
   hd.BitRate = 0;
   hd.MaxDecodePictureBufferCount = d->layers;
   if (!d12v_dec_step(d, "create_decoder_heap",
                      c->vdev->lpVtbl->CreateVideoDecoderHeap(c->vdev, &hd, &IID_ID3D12VideoDecoderHeap,
                                                              (void **)&d->heap)))
      return D12V_DEC_FAILED;
   if (!d12v_dec_step(d, "create_texture",
                      d12v_tex_create(c->dev, fmt, d->tex_width, d->tex_height, (UINT16)d->layers, D3D12_RESOURCE_FLAG_NONE,
                                      &d->tex)))
      return D12V_DEC_FAILED;
   d12v_tex_layout(c->dev, &d->tex, 0, &d->lay);
   hr = d12v_queue_open(c->dev, D3D12_COMMAND_LIST_TYPE_VIDEO_DECODE, &d->dq);
   if (FAILED(hr)) {
      d12v_dec_take_queue_step(d, &d->dq, "decode_queue", hr);
      return D12V_DEC_FAILED;
   }
   /* 码流拷贝与读回都只是拷贝，用复制队列：核心级设备只有计算与复制队列，直接队列
    * 在建队列处被运行时拒绝（同一写法在更高等级的设备上同样成立）。 */
   hr = d12v_queue_open(c->dev, D3D12_COMMAND_LIST_TYPE_COPY, &d->cq);
   if (FAILED(hr)) {
      d12v_dec_take_queue_step(d, &d->cq, "copy_queue", hr);
      return D12V_DEC_FAILED;
   }
   if (!d12v_dec_step(d, "stream_buffer",
                      d12p_buffer_create(c->dev, D3D12_HEAP_TYPE_DEFAULT, stream_cap, D3D12_RESOURCE_FLAG_NONE,
                                         &d->stream)) ||
       !d12v_dec_step(d, "upload_buffer",
                      d12p_buffer_create(c->dev, D3D12_HEAP_TYPE_UPLOAD, stream_cap, D3D12_RESOURCE_FLAG_NONE,
                                         &d->upload)) ||
       !d12v_dec_step(d, "upload_map", d->upload->lpVtbl->Map(d->upload, 0, NULL, (void **)&d->upload_map)))
      return D12V_DEC_FAILED;
   /* 参考帧表：第 i 项是数组第 i 层的平面 0 */
   for (UINT i = 0; i < d->layers; i++) {
      d->ref_tex[i] = d->tex.res;
      d->ref_sub[i] = d12v_pure_subresource(0, i, 0, 1, d->layers);
      d->ref_heap[i] = d->heap;
   }
   return D12V_DEC_OK;
}

/* 把 bytes 字节的码流放到码流缓冲的 offset 处：写进上传缓冲的同一位置，在直接队列上
 * CopyBufferRegion 并等完（缓冲执行完毕后衰减回 COMMON）。 */
static HRESULT
d12v_dec_stage(D12V_DEC *d, const uint8_t *data, UINT bytes, UINT64 offset)
{
   HRESULT hr;

   if (offset + bytes > d->stream_cap) {
      d12v_dec_step(d, "stream_capacity", E_INVALIDARG);
      return E_INVALIDARG;
   }
   memcpy(d->upload_map + offset, data, bytes);
   hr = d12v_queue_begin(&d->cq);
   if (SUCCEEDED(hr)) {
      d->cq.gfx->lpVtbl->CopyBufferRegion(d->cq.gfx, d->stream, offset, d->upload, offset, bytes);
      hr = d12v_queue_finish(&d->cq);
   }
   if (FAILED(hr))
      d12v_dec_take_queue_step(d, &d->cq, "stream_copy", hr);
   return hr;
}

/* 解码列表开始录制 */
static HRESULT
d12v_dec_begin(D12V_DEC *d)
{
   const HRESULT hr = d12v_queue_begin(&d->dq);

   if (FAILED(hr))
      d12v_dec_take_queue_step(d, &d->dq, "decode_begin", hr);
   return hr;
}

/* 一层两个平面（或单平面）的转换。to_decode 为 1 时 COMMON → state，否则 state → COMMON。 */
static unsigned
d12v_dec_layer_barriers(const D12V_DEC *d, UINT layer, D3D12_RESOURCE_STATES state, int to_decode,
                        D3D12_RESOURCE_BARRIER *b)
{
   const unsigned planes = d12v_format_planes(d->fmt);

   for (unsigned p = 0; p < planes; p++) {
      memset(&b[p], 0, sizeof(b[p]));
      b[p].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
      b[p].Transition.pResource = d->tex.res;
      b[p].Transition.Subresource = d12v_pure_subresource(0, layer, p, 1, d->layers);
      b[p].Transition.StateBefore = to_decode ? D3D12_RESOURCE_STATE_COMMON : state;
      b[p].Transition.StateAfter = to_decode ? state : D3D12_RESOURCE_STATE_COMMON;
   }
   return planes;
}

/* 录一帧：码流 COMMON → VIDEO_DECODE_READ，输出层 → VIDEO_DECODE_WRITE，其余各层 → VIDEO_DECODE_READ；
 * DecodeFrame；再全部转回 COMMON。 */
static void
d12v_dec_record(D12V_DEC *d, const D12V_DEC_FRAME *f)
{
   D3D12_RESOURCE_BARRIER b[1 + D12V_DEC_MAX_LAYERS * D12V_MAX_PLANES];
   D3D12_VIDEO_DECODE_INPUT_STREAM_ARGUMENTS in;
   D3D12_VIDEO_DECODE_OUTPUT_STREAM_ARGUMENTS out;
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
   out.pOutputTexture2D = d->tex.res;
   out.OutputSubresource = d12v_pure_subresource(0, f->layer, 0, 1, d->layers);
   out.ConversionArguments.Enable = FALSE;
   d->dq.dec->lpVtbl->DecodeFrame(d->dq.dec, d->dec, &out, &in);

   for (unsigned i = 0; i < nb; i++) {
      const D3D12_RESOURCE_STATES s = b[i].Transition.StateBefore;

      b[i].Transition.StateBefore = b[i].Transition.StateAfter;
      b[i].Transition.StateAfter = s;
   }
   d->dq.dec->lpVtbl->ResourceBarrier(d->dq.dec, nb, b);
}

/* 关解码列表、执行、等栅栏 */
static HRESULT
d12v_dec_end(D12V_DEC *d)
{
   const HRESULT hr = d12v_queue_finish(&d->dq);

   if (FAILED(hr))
      d12v_dec_take_queue_step(d, &d->dq, "decode_execute", hr);
   return hr;
}

/* 解一帧：d12v_dec_stage、d12v_dec_begin、d12v_dec_record、d12v_dec_end */
static HRESULT
d12v_dec_frame(D12V_DEC *d, const D12V_DEC_FRAME *f)
{
   HRESULT hr;

   if (f->layer >= d->layers) {
      d12v_dec_step(d, "layer_range", E_INVALIDARG);
      return E_INVALIDARG;
   }
   hr = d12v_dec_stage(d, f->stream, f->stream_bytes, f->offset);
   if (SUCCEEDED(hr))
      hr = d12v_dec_begin(d);
   if (FAILED(hr))
      return hr;
   d12v_dec_record(d, f);
   return d12v_dec_end(d);
}

/* 把第 layer 层读回成紧凑排列（d->lay.packed_bytes 字节；Y 平面 d->lay.rows[0] 行、每行
 * d->lay.row_bytes[0] 字节，其后是 UV 平面） */
static HRESULT
d12v_dec_read(D12V_DEC *d, UINT layer, void *out)
{
   const HRESULT hr = d12v_tex_readback(d->dev, &d->cq, &d->tex, layer, out);

   if (FAILED(hr))
      d12v_dec_take_queue_step(d, &d->cq, "readback", hr);
   return hr;
}

/* 读回的紧凑排列里 UV 平面的起点 */
static const uint8_t *
d12v_dec_uv(const D12V_DEC *d, const uint8_t *buf)
{
   return buf + (size_t)d->lay.rows[0] * (size_t)d->lay.row_bytes[0];
}

/* 读回一层，按向量的口径算可见区 w×h 的 CRC32（bps 是每样本字节数） */
static HRESULT
d12v_dec_crc(D12V_DEC *d, UINT layer, uint8_t *buf, UINT w, UINT h, UINT bps, uint32_t *crc)
{
   const HRESULT hr = d12v_dec_read(d, layer, buf);

   if (SUCCEEDED(hr))
      *crc = d12v_pure_crc_nv(buf, (size_t)d->lay.row_bytes[0], d12v_dec_uv(d, buf), (size_t)d->lay.row_bytes[1],
                              (size_t)w * bps, h);
   return hr;
}

/* ---- H.264 的码流遍历 ----------------------------------------------------------
 * 照 vdecprobe.c 的 VpParseInto：按 Annex B 切 NAL，解析 SPS、PPS 与片头，按帧界（first_mb_in_slice
 * 为 0）收齐一帧的片，VphDecodePicture 推出 POC、填 DXVA 并更新 DPB，VphPackPicture 把这一帧的片
 * 排成这一帧自己的码流。输出层取 DPB 里没有作参考的最小层号（d12v_pure_free_layer）。 */

typedef struct D12V_H264_PIC {
   DXVA_PicParams_H264 pic;
   DXVA_Qmatrix_H264 qm;
   DXVA_Slice_H264_Short slices[VPH_MAX_SLICES];
   UINT slice_count;
   const uint8_t *data; /* 这一帧的码流（只有这一帧的片） */
   UINT bytes;
   UINT index;          /* 解码顺序的帧号 */
   UINT layer;          /* 输出层 = CurrPic.Index7Bits */
} D12V_H264_PIC;

/* 一帧的回调：返回 1 = 继续，0 = 停止（原因由回调自己记） */
typedef int (*D12V_H264_VISIT)(void *ctx, const D12V_H264_PIC *p);

typedef struct D12V_H264_WALK {
   VPH_DPB dpb;
   VPH_SPS sps;
   VPH_PPS pps;
   VPH_SLICE slices[VPH_MAX_SLICES];
   uint32_t count;
   D12V_H264_PIC p;
   uint8_t *pack;   /* 一帧的码流，容量 = 整段长度 */
   size_t pack_cap;
   UINT layers;
   UINT index;
} D12V_H264_WALK;

/* 收齐的一帧：填 DXVA、排码流、回调。返回 1 = 继续。 */
static int
d12v_h264_store(D12V_H264_WALK *w, const uint8_t *data, size_t bytes, D12V_H264_VISIT visit, void *ctx, char *why,
                size_t cap)
{
   uint32_t used[VPH_MAX_DPB];
   size_t need = 0;
   int layer, rc;

   for (uint32_t i = 0; i < w->dpb.Count && i < VPH_MAX_DPB; i++)
      used[i] = w->dpb.Entry[i].SurfaceIndex;
   layer = d12v_pure_free_layer(used, w->dpb.Count < VPH_MAX_DPB ? w->dpb.Count : VPH_MAX_DPB, w->layers);
   if (layer < 0) {
      snprintf(why, cap, "frame %u: no free layer among %u (dpb=%u)", w->index, w->layers, w->dpb.Count);
      return 0;
   }
   memset(&w->p, 0, sizeof(w->p));
   rc = VphDecodePicture(&w->dpb, &w->sps, &w->pps, w->slices, w->count, (uint32_t)layer, &w->p.pic, &w->p.qm,
                         w->p.slices, NULL);
   if (rc != VPH_OK) {
      snprintf(why, cap, "frame %u: VphDecodePicture returned %d", w->index, rc);
      return 0;
   }
   rc = VphPackPicture(data, bytes, w->p.slices, w->count, w->pack, w->pack_cap, &need);
   if (rc != VPH_OK) {
      snprintf(why, cap, "frame %u: VphPackPicture returned %d (%u slice(s), %zu byte(s))", w->index, rc, w->count,
               need);
      return 0;
   }
   w->p.slice_count = w->count;
   w->p.data = w->pack;
   w->p.bytes = (UINT)need;
   w->p.index = w->index++;
   w->p.layer = (UINT)layer;
   w->count = 0;
   return visit(ctx, &w->p);
}

/* 遍历一段 H.264 码流，逐帧回调。返回 1 = 走完或回调要求停止；0 = 码流解析失败（why 写原因）。 */
static int
d12v_h264_walk(const uint8_t *data, size_t bytes, UINT layers, D12V_H264_VISIT visit, void *ctx, char *why, size_t cap)
{
   D12V_H264_WALK *w = (D12V_H264_WALK *)calloc(1, sizeof(*w));
   uint8_t *rbsp = (uint8_t *)malloc(bytes + 1u);
   size_t pos = 0;
   VPH_NAL nal;
   int have_sps = 0, have_pps = 0, ret = 1, go = 1;

   if (w == NULL || rbsp == NULL || (w->pack = (uint8_t *)malloc(bytes + 16u)) == NULL) {
      snprintf(why, cap, "out of memory for a %zu-byte stream", bytes);
      if (w != NULL)
         free(w->pack);
      free(w);
      free(rbsp);
      return 0;
   }
   w->pack_cap = bytes + 16u;
   w->layers = layers;
   VphDpbInit(&w->dpb);
   while (go && VphNextNal(data, bytes, &pos, &nal) != 0) {
      const uint8_t header = data[nal.Header];
      const uint32_t type = (uint32_t)(header & 0x1Fu);
      size_t rbsp_bytes = 0;
      VPH_BITS bits;

      if (VphUnescape(data + nal.Payload, nal.End - nal.Payload, rbsp, bytes + 1u, &rbsp_bytes) != VPH_OK) {
         snprintf(why, cap, "NAL type %u: the emulation-prevention bytes could not be removed", type);
         ret = 0;
         break;
      }
      VphBitsInit(&bits, rbsp, rbsp_bytes);
      if (type == 7u) {
         if (VphParseSps(&bits, &w->sps) != VPH_OK) {
            snprintf(why, cap, "SPS parse returned %d", bits.Err);
            ret = 0;
            break;
         }
         have_sps = 1;
      } else if (type == 8u) {
         if (!have_sps || VphParsePps(&bits, &w->sps, &w->pps) != VPH_OK) {
            snprintf(why, cap, "PPS parse returned %d (SPS seen: %d)", bits.Err, have_sps);
            ret = 0;
            break;
         }
         have_pps = 1;
      } else if (type == 5u || type == 1u) {
         VPH_SLICE s;

         if (!have_sps || !have_pps) {
            snprintf(why, cap, "a slice appeared before SPS or PPS");
            ret = 0;
            break;
         }
         if (VphParseSliceHeader(&bits, &w->sps, &w->pps, header, (uint32_t)nal.StartCode,
                                 (uint32_t)(nal.End - nal.StartCode), &s) != VPH_OK) {
            snprintf(why, cap, "frame %u: slice header parse returned %d", w->index, bits.Err);
            ret = 0;
            break;
         }
         if (s.FirstMbInSlice == 0u && w->count != 0u) {
            why[0] = '\0';
            go = d12v_h264_store(w, data, bytes, visit, ctx, why, cap);
            if (!go && why[0] != '\0') {
               ret = 0;
               break;
            }
            if (!go)
               break;
         }
         if (w->count >= VPH_MAX_SLICES) {
            snprintf(why, cap, "frame %u has more than %u slices", w->index, VPH_MAX_SLICES);
            ret = 0;
            break;
         }
         w->slices[w->count++] = s;
      }
   }
   if (ret && go && w->count != 0u) {
      why[0] = '\0';
      if (!d12v_h264_store(w, data, bytes, visit, ctx, why, cap) && why[0] != '\0')
         ret = 0;
   }
   free(rbsp);
   free(w->pack);
   free(w);
   return ret;
}

/* ---- -vdec 的一项：段的结果与判定 ----------------------------------------------- */

typedef struct D12V_VDEC_SEG {
   const char *name;
   unsigned decoded;  /* 提交解码的帧数 */
   unsigned compared; /* 比过输出的帧数 */
   unsigned pass;     /* 与向量相同的帧数 */
   char first[200];   /* 第一处不符 */
} D12V_VDEC_SEG;

/* 一项的累计 */
typedef struct D12V_VDEC_ITEM {
   D12V_CTX *c;
   unsigned segs;        /* 运行的段数 */
   unsigned skipped;     /* 别家显卡上跳过的段数 */
   char skip_list[256];  /* 跳过的段与原因 */
   const char *skip_reason; /* 第一个跳过的段的原因（全部段都跳过时作整项的原因） */
   int stop;             /* 被拒或探针数据不成立：不再运行后面的段 */
} D12V_VDEC_ITEM;

/* 别家显卡上不建任何对象的段（按段名列出，不按尺寸推断）。电脑上的 NVIDIA 显卡对这几段的
 * 尺寸在 DECODE_SUPPORT 里报 SUPPORTED，建解码器成功，而建解码器堆（以及查 DECODER_HEAP_SIZE）
 * 返回 DXGI_ERROR_DEVICE_REMOVED、设备被移除（DXGI_ERROR_DRIVER_INTERNAL_ERROR）。这是显卡驱动
 * 的问题；设备被移除会让整项判 FAIL、其后的段不再运行。本驱动上照常运行并比对。 */
static const char *const d12v_vendor_small_segments[] = {
   "vp9-conf-size-66x66",
   "vp9-conf-10bit-yuv420",
   "av1-1-b8-01-size-66x66",
};
#define D12V_REASON_VENDOR_SMALL "vendor_small_size_device_removed"

/* 胶片颗粒的段：只在本驱动上与向量的 MD5 比。本探针的输出层同时是参考层、不开解码转换；这种
 * 布局下别家显卡把未加颗粒的帧写进输出层（电脑上的 NVIDIA 显卡：把 apply_grain 清 0 后解出的
 * MD5 与不清时逐帧相同），而向量的 MD5 含颗粒。别家显卡上照常解码，读数写进 INFO 行，该项按
 * "本驱动的取值"打 SKIP reason=driver_specific_value。 */
static const char *const d12v_grain_segments[] = {
   "av1-1-b8-23-film_grain-50",
   "av1-1-b10-23-film_grain-50",
};

static int
d12v_vdec_name_in(const char *name, const char *const *list, size_t n)
{
   for (size_t i = 0; i < n; i++)
      if (strcmp(name, list[i]) == 0)
         return 1;
   return 0;
}

/* 别家显卡上按名单跳过一段：打一行明细并记下。返回 1 = 跳过。 */
static int
d12v_vdec_vendor_skip(D12V_VDEC_ITEM *it, const char *seg)
{
   if (it->c->own || !d12v_vdec_name_in(seg, d12v_vendor_small_segments,
                                        sizeof(d12v_vendor_small_segments) / sizeof(d12v_vendor_small_segments[0])))
      return 0;
   d12v_line(it->c, "SKIP segment=%s reason=%s (other GPU reports DECODE_SUPPORT SUPPORTED for this size but creating "
                    "the decoder heap removes the device; no object is created)",
             seg, D12V_REASON_VENDOR_SMALL);
   it->skipped++;
   if (it->skip_reason == NULL)
      it->skip_reason = D12V_REASON_VENDOR_SMALL;
   d12v_append(it->skip_list, sizeof(it->skip_list), ",", seg);
   return 1;
}

/* 打开会话的结果按两层落到判定。返回 1 = 会话可用。 */
static int
d12v_vdec_opened(D12V_VDEC_ITEM *it, D12V_DEC *d, int rc, const char *seg)
{
   D12V_CTX *c = it->c;
   char buf[200];

   if (rc == D12V_DEC_OK)
      return 1;
   if (rc == D12V_DEC_FAILED) {
      d12v_line(c, "segment=%s size=%ux%u support=0x%x config=0x%x tier=%u step=%s hr=0x%08lx", seg, d->width, d->height,
                (unsigned)d->support.SupportFlags, (unsigned)d->support.ConfigurationFlags,
                (unsigned)d->support.DecodeTier, d->step, (unsigned long)d->hr);
      d12v_reject(c, d->step, d->hr);
      it->stop = 1;
      return 0;
   }
   snprintf(buf, sizeof(buf), "%s:%s(%ux%u support=0x%x config=0x%x tier=%u)", seg,
            rc == D12V_DEC_REF_ONLY ? "reference_only_required" : "decode_support", d->width, d->height,
            (unsigned)d->support.SupportFlags, (unsigned)d->support.ConfigurationFlags, (unsigned)d->support.DecodeTier);
   d12v_line(c, "segment=%s skip=%s size=%ux%u support=0x%x config=0x%x tier=%u", seg,
             rc == D12V_DEC_REF_ONLY ? "reference_only_required" : "decode_support", d->width, d->height,
             (unsigned)d->support.SupportFlags, (unsigned)d->support.ConfigurationFlags,
             (unsigned)d->support.DecodeTier);
   if (c->own) {
      d12v_fail(c, "step=%s segment=%s size=%ux%u support=0x%x config=0x%x",
                rc == D12V_DEC_REF_ONLY ? "reference_only_required" : "decode_support", seg, d->width, d->height,
                (unsigned)d->support.SupportFlags, (unsigned)d->support.ConfigurationFlags);
      it->stop = 1;
   } else {
      it->skipped++;
      if (it->skip_reason == NULL)
         it->skip_reason = "decode_support";
      d12v_append(it->skip_list, sizeof(it->skip_list), ",", buf);
   }
   return 0;
}

/* 一段结束：打一行明细；解码或读回失败时按被拒处理 */
static void
d12v_vdec_seg_end(D12V_VDEC_ITEM *it, D12V_DEC *d, const D12V_VDEC_SEG *s, const char *broken)
{
   D12V_CTX *c = it->c;

   d12v_line(c, "segment=%s size=%ux%u format=%s tex_height=%u frames=%u compared=%u pass=%u first_mismatch=%s%s%s",
             s->name, d->width, d->height, d12v_pure_format_name(d->fmt), d->tex_height, s->decoded, s->compared,
             s->pass, s->first[0] != '\0' ? s->first : "none", broken != NULL ? " broken=" : "",
             broken != NULL ? broken : "");
   if (broken != NULL) {
      d12v_fail(c, "segment=%s %s", s->name, broken);
      it->stop = 1;
   } else if (d->step != NULL) {
      d12v_line(c, "segment=%s step=%s hr=0x%08lx", s->name, d->step, (unsigned long)d->hr);
      d12v_reject(c, d->step, d->hr);
      it->stop = 1;
   } else if (s->first[0] != '\0' &&
              d12v_vdec_name_in(s->name, d12v_grain_segments, sizeof(d12v_grain_segments) / sizeof(d12v_grain_segments[0]))) {
      /* 胶片颗粒的段：本驱动的取值（本驱动上 FAIL，别家显卡上 INFO 与 SKIP reason=driver_specific_value） */
      d12v_own(c, 0, "segment=%s pass=%u/%u first %s (film grain not applied to the output layer that is also the "
                     "reference)",
               s->name, s->pass, s->compared, s->first);
   } else if (s->first[0] != '\0') {
      d12v_fail(c, "segment=%s %s", s->name, s->first);
   }
   it->segs++;
}

/* 记一帧的比对结果；不符时记第一处 */
static void
d12v_vdec_compare(D12V_VDEC_SEG *s, int same, const char *fmt, ...)
{
   s->compared++;
   if (same) {
      s->pass++;
   } else if (s->first[0] == '\0') {
      va_list ap;

      va_start(ap, fmt);
      vsnprintf(s->first, sizeof(s->first), fmt, ap);
      va_end(ap);
   }
}

/* 项末：别家显卡上全部段都跳过时打 SKIP */
static void
d12v_vdec_item_end(D12V_VDEC_ITEM *it)
{
   if (it->skipped != 0)
      d12v_line(it->c, "skipped_segments=%u list=%s", it->skipped, it->skip_list);
   if (!it->stop && it->segs == 0 && it->skipped != 0)
      d12v_skip(it->c, "reason=%s segments=%s", it->skip_reason, it->skip_list);
}

/* profile 有没有报出（DECODE_PROFILES 里有没有）。返回 1 = 报出，0 = 没有报出；两次查询之一失败时
 * 不当作没有报出：打印、按 d12v_reject(c, "decode_profiles", hr) 记下并返回 -1。 */
static int
d12v_vdec_profile_reported(D12V_CTX *c, const GUID *profile)
{
   D3D12_FEATURE_DATA_VIDEO_DECODE_PROFILE_COUNT pc;
   D3D12_FEATURE_DATA_VIDEO_DECODE_PROFILES ps;
   GUID list[64];
   HRESULT hr;

   memset(&pc, 0, sizeof(pc));
   hr = c->vdev->lpVtbl->CheckFeatureSupport(c->vdev, D3D12_FEATURE_VIDEO_DECODE_PROFILE_COUNT, &pc, (UINT)sizeof(pc));
   if (FAILED(hr) || pc.ProfileCount == 0) {
      d12v_line(c, "DECODE_PROFILE_COUNT hr=0x%08lx count=%u", (unsigned long)hr, pc.ProfileCount);
      if (FAILED(hr)) {
         d12v_reject(c, "decode_profiles", hr);
         return -1;
      }
      return 0;
   }
   memset(&ps, 0, sizeof(ps));
   ps.ProfileCount = pc.ProfileCount < 64u ? pc.ProfileCount : 64u;
   ps.pProfiles = list;
   hr = c->vdev->lpVtbl->CheckFeatureSupport(c->vdev, D3D12_FEATURE_VIDEO_DECODE_PROFILES, &ps, (UINT)sizeof(ps));
   if (FAILED(hr)) {
      d12v_line(c, "DECODE_PROFILES hr=0x%08lx", (unsigned long)hr);
      d12v_reject(c, "decode_profiles", hr);
      return -1;
   }
   for (UINT i = 0; i < ps.ProfileCount; i++)
      if (d12v_pure_guid_eq(&list[i], profile))
         return 1;
   return 0;
}

/* 一项开始：解码区域与 profile。返回 1 = 照常解码各段；0 = 已经定论（PASS、SKIP 或 FAIL）。
 * expect 是 -expect-* 的下标，或 D12V_EXP_UNIT_*（报不报按所在视频单元推，d12v_plan_expect）。 */
static int
d12v_vdec_start(D12V_CTX *c, const GUID *profile, int expect)
{
   const char *pname = d12v_pure_profile_name(profile);
   int reported;

   if (!c->area.VideoDecodeSupport) {
      d12v_line(c, "skipped area_decode=0 area_hr=0x%08lx", (unsigned long)c->area_hr);
      d12v_reject(c, "decode_area", c->area_hr);
      return 0;
   }
   reported = d12v_vdec_profile_reported(c, profile);
   if (reported < 0)
      return 0; /* 查询失败，已按被拒记下 */
   if (c->own) {
      const int e = d12v_plan_expect(c, expect);
      const D12V_JUDGE j = d12v_pure_expect(reported, e);

      d12v_line(c, "profile=%s reported=%d expect=%s judge=%s", pname, reported,
                d12v_plan_expect_text(expect, e), d12v_pure_judge_name(j));
      if (j == D12V_JUDGE_FAIL) {
         d12v_fail(c, "profile=%s reported=%d expect=%s", pname, reported,
                   d12v_plan_expect_text(expect, e));
         return 0;
      }
      if (j == D12V_JUDGE_SKIP) {
         d12v_skip(c, "reason=profile_not_reported profile=%s", pname);
         return 0;
      }
      return reported; /* 报了就解；-expect off 且没报时到此为 PASS */
   }
   d12v_line(c, "profile=%s reported=%d", pname, reported);
   if (!reported) {
      d12v_skip(c, "reason=profile_not_reported profile=%s", pname);
      return 0;
   }
   return 1;
}

/* ---- H.264（vdec_h264、vdec_offset） --------------------------------------------- */

typedef struct D12V_H264_RUN {
   D12V_DEC *d;
   const VDV_SEGMENT *seg;
   D12V_VDEC_SEG s;
   uint8_t *buf;     /* 读回缓冲 */
   UINT64 offset;    /* 码流偏移 */
   char broken[200]; /* 探针自己的数据不成立 */
} D12V_H264_RUN;

static int
d12v_h264_visit(void *ctx, const D12V_H264_PIC *p)
{
   D12V_H264_RUN *r = (D12V_H264_RUN *)ctx;
   D12V_DEC_FRAME f;
   uint32_t got = 0, want = 0;

   memset(&f, 0, sizeof(f));
   f.pic = &p->pic;
   f.pic_bytes = (UINT)sizeof(p->pic);
   f.qm = &p->qm;
   f.qm_bytes = (UINT)sizeof(p->qm);
   f.slices = p->slices;
   f.slice_bytes = (UINT)(p->slice_count * sizeof(DXVA_Slice_H264_Short));
   f.stream = p->data;
   f.stream_bytes = p->bytes;
   f.offset = r->offset;
   f.layer = p->layer;
   if (FAILED(d12v_dec_frame(r->d, &f)))
      return 0;
   r->s.decoded++;
   if (!d12v_pure_h264_vector_crc(r->seg, p->index, &want)) {
      snprintf(r->broken, sizeof(r->broken), "the vector header has no frame with decode index %u", p->index);
      return 0;
   }
   if (FAILED(d12v_dec_crc(r->d, p->layer, r->buf, r->seg->Width, r->seg->Height, 1u, &got)))
      return 0;
   d12v_vdec_compare(&r->s, got == want, "frame=%u layer=%u crc=0x%08X want=0x%08X", p->index, p->layer, got, want);
   return 1;
}

/* 一段 H.264：每帧码流放在 offset 处 */
static void
d12v_h264_segment(D12V_VDEC_ITEM *it, const VDV_SEGMENT *seg, UINT64 offset)
{
   D12V_DEC d;
   D12V_H264_RUN r;
   char why[200];
   const int rc = d12v_dec_open(it->c, &D3D12_VIDEO_DECODE_PROFILE_H264, DXGI_FORMAT_NV12, seg->Width, seg->Height,
                                D12V_DEC_LAYERS_AVC, offset + seg->Bytes + 16u, &d);

   memset(&r, 0, sizeof(r));
   r.s.name = seg->Name;
   if (d12v_vdec_opened(it, &d, rc, seg->Name)) {
      r.d = &d;
      r.seg = seg;
      r.offset = offset;
      r.buf = (uint8_t *)malloc((size_t)d.lay.packed_bytes);
      why[0] = '\0';
      if (r.buf == NULL)
         snprintf(r.broken, sizeof(r.broken), "out of memory for the %llu-byte readback",
                  (unsigned long long)d.lay.packed_bytes);
      else if (!d12v_h264_walk(seg->Data, seg->Bytes, d.layers, d12v_h264_visit, &r, why, sizeof(why)))
         snprintf(r.broken, sizeof(r.broken), "%s", why);
      d12v_vdec_seg_end(it, &d, &r.s, r.broken[0] != '\0' ? r.broken : NULL);
      free(r.buf);
   }
   d12v_dec_close(&d);
}

static void
d12v_vdec_h264(D12V_CTX *c)
{
   D12V_VDEC_ITEM it;

   memset(&it, 0, sizeof(it));
   it.c = c;
   if (!d12v_vdec_start(c, &D3D12_VIDEO_DECODE_PROFILE_H264, D12V_EXP_H264))
      return;
   for (unsigned i = 0; i < VDV_SEGMENT_COUNT && !it.stop; i++)
      d12v_h264_segment(&it, &k_vdv_segments[i], 0);
   d12v_vdec_item_end(&it);
}

/* vdec_offset：H.264 main 一段，每帧的码流放在缓冲的非零对齐偏移 256 处 */
static void
d12v_vdec_offset(D12V_CTX *c)
{
   D12V_VDEC_ITEM it;

   memset(&it, 0, sizeof(it));
   it.c = c;
   if (!d12v_vdec_start(c, &D3D12_VIDEO_DECODE_PROFILE_H264, D12V_EXP_H264))
      return;
   for (unsigned i = 0; i < VDV_SEGMENT_COUNT; i++)
      if (strcmp(k_vdv_segments[i].Name, "main") == 0) {
         d12v_line(c, "segment=%s stream_offset=%u offset_rule=\"#define D3D12_VIDEO_DECODE_MIN_BITSTREAM_OFFSET_ALIGNMENT "
                      "( 256 ); ID3D12VideoDecodeCommandList::DecodeFrame: The resource in "
                      "D3D12_VIDEO_DECODE_COMPRESSED_BITSTREAM::Offset must be "
                      "D3D12_VIDEO_DECODE_MIN_BITSTREAM_OFFSET_ALIGNMENT byte aligned.\" (um\\d3d12.h, debug layer 1110)",
                   k_vdv_segments[i].Name, D12V_DEC_STREAM_OFFSET);
         d12v_h264_segment(&it, &k_vdv_segments[i], D12V_DEC_STREAM_OFFSET);
      }
   if (it.segs == 0 && it.skipped == 0 && !it.stop)
      d12v_fail(c, "the H.264 vector header has no segment named main");
   d12v_vdec_item_end(&it);
}

/* ---- HEVC（vdec_hevc、vdec_hevc10） ------------------------------------------- */

static void
d12v_hevc_segment(D12V_VDEC_ITEM *it, const VDVH_SEGMENT *seg)
{
   const int ten = seg->BitDepth >= 10u;
   const GUID *profile = ten ? &D3D12_VIDEO_DECODE_PROFILE_HEVC_MAIN10 : &D3D12_VIDEO_DECODE_PROFILE_HEVC_MAIN;
   size_t cap = 0;
   D12V_DEC d;
   D12V_VDEC_SEG s;
   uint8_t *buf = NULL;
   const char *broken = NULL;
   char bb[200];
   int rc;

   for (uint32_t i = 0; i < seg->FrameCount; i++)
      if (seg->Frames[i].Bytes > cap)
         cap = seg->Frames[i].Bytes;
   rc = d12v_dec_open(it->c, profile, ten ? DXGI_FORMAT_P010 : DXGI_FORMAT_NV12, seg->CodedWidth, seg->CodedHeight,
                      D12V_DEC_LAYERS_AVC, cap + 16u, &d);
   memset(&s, 0, sizeof(s));
   s.name = seg->Name;
   if (d12v_vdec_opened(it, &d, rc, seg->Name)) {
      buf = (uint8_t *)malloc((size_t)d.lay.packed_bytes);
      if (buf == NULL)
         broken = "out of memory for the readback";
      for (uint32_t i = 0; buf != NULL && broken == NULL && i < seg->FrameCount; i++) {
         const VDVH_FRAME *vf = &seg->Frames[i];
         DXVA_PicParams_HEVC pic;
         DXVA_Qmatrix_HEVC qm;
         D12V_DEC_FRAME f;
         uint32_t got = 0;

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
         if (f.layer >= d.layers) {
            snprintf(bb, sizeof(bb), "frame %u: CurrPic.Index7Bits %u is outside the %u layers", i, f.layer, d.layers);
            broken = bb;
            break;
         }
         if (FAILED(d12v_dec_frame(&d, &f)))
            break;
         s.decoded++;
         if (!vf->Display)
            continue;
         if (FAILED(d12v_dec_crc(&d, f.layer, buf, seg->Width, seg->Height, ten ? 2u : 1u, &got)))
            break;
         d12v_vdec_compare(&s, got == vf->Crc32, "frame=%u layer=%u poc=%d crc=0x%08X want=0x%08X", i, f.layer,
                           (int)vf->Poc, got, vf->Crc32);
      }
      d12v_vdec_seg_end(it, &d, &s, broken);
      free(buf);
   }
   d12v_dec_close(&d);
}

static void
d12v_vdec_hevc_depth(D12V_CTX *c, uint32_t depth)
{
   D12V_VDEC_ITEM it;

   memset(&it, 0, sizeof(it));
   it.c = c;
   if (!d12v_vdec_start(c, depth >= 10u ? &D3D12_VIDEO_DECODE_PROFILE_HEVC_MAIN10 : &D3D12_VIDEO_DECODE_PROFILE_HEVC_MAIN,
                        D12V_EXP_HEVC))
      return;
   for (unsigned i = 0; i < VDVH_SEGMENT_COUNT && !it.stop; i++)
      if (k_vdvh_segments[i].BitDepth == depth)
         d12v_hevc_segment(&it, &k_vdvh_segments[i]);
   d12v_vdec_item_end(&it);
}

static void
d12v_vdec_hevc(D12V_CTX *c)
{
   d12v_vdec_hevc_depth(c, 8u);
}

static void
d12v_vdec_hevc10(D12V_CTX *c)
{
   d12v_vdec_hevc_depth(c, 10u);
}

/* ---- VP9（vdec_vp9、vdec_vp9p2） ---------------------------------------------- */

static void
d12v_vp9_segment(D12V_VDEC_ITEM *it, const VDV_VP9_SEGMENT *seg)
{
   const int ten = seg->Profile == 2u;
   size_t cap = 0;
   D12V_DEC d;
   D12V_VDEC_SEG s;
   VPP9_STATE st;
   uint8_t *buf = NULL;
   const char *broken = NULL;
   char bb[200];
   int rc;

   if (d12v_vdec_vendor_skip(it, seg->Name))
      return;
   for (uint32_t i = 0; i < seg->FrameCount; i++)
      if (seg->Frames[i].Bytes > cap)
         cap = seg->Frames[i].Bytes;
   rc = d12v_dec_open(it->c, ten ? &D3D12_VIDEO_DECODE_PROFILE_VP9_10BIT_PROFILE2 : &D3D12_VIDEO_DECODE_PROFILE_VP9,
                      ten ? DXGI_FORMAT_P010 : DXGI_FORMAT_NV12, seg->Width, seg->Height, D12V_DEC_LAYERS_VPX, cap + 16u,
                      &d);
   memset(&s, 0, sizeof(s));
   s.name = seg->Name;
   Vpp9StateInit(&st);
   if (d12v_vdec_opened(it, &d, rc, seg->Name)) {
      buf = (uint8_t *)malloc((size_t)d.lay.packed_bytes);
      if (buf == NULL)
         broken = "out of memory for the readback";
      for (uint32_t i = 0; buf != NULL && broken == NULL && i < seg->FrameCount; i++) {
         const VDV_VP9_FRAME *vf = &seg->Frames[i];
         VPP9_HEADER h;
         VPP9_DXVA dx;
         D12V_DEC_FRAME f;
         uint32_t got = 0, layer;

         if (Vpp9ParseHeader(vf->Data, vf->Bytes, &st.Slots, &h) != VPP9_OK) {
            snprintf(bb, sizeof(bb), "frame %u: the uncompressed header could not be parsed: %s = %u", i,
                     h.ErrField != NULL ? h.ErrField : "?", (unsigned)h.ErrValue);
            broken = bb;
            break;
         }
         if (vf->ShowExisting) {
            /* show_existing_frame 不提交：读回所指槽的表面 */
            if (h.ShowExistingRef >= 8u || st.SlotSurface[h.ShowExistingRef] == VPP9_NO_SURFACE) {
               snprintf(bb, sizeof(bb), "frame %u: show_existing_frame refers to an empty slot %u", i,
                        (unsigned)h.ShowExistingRef);
               broken = bb;
               break;
            }
            layer = st.SlotSurface[h.ShowExistingRef];
         } else {
            if (Vpp9FrameBuild(&h, vf->Bytes, &st, &dx) != VPP9_OK) {
               snprintf(bb, sizeof(bb), "frame %u: the DXVA structures could not be filled", i);
               broken = bb;
               break;
            }
            layer = dx.Pic.CurrPic.Index7Bits;
            memset(&f, 0, sizeof(f));
            f.pic = &dx.Pic;
            f.pic_bytes = (UINT)sizeof(dx.Pic);
            f.slices = &dx.Slice;
            f.slice_bytes = (UINT)sizeof(dx.Slice);
            f.stream = vf->Data;
            f.stream_bytes = vf->Bytes;
            f.layer = layer;
            if (FAILED(d12v_dec_frame(&d, &f)))
               break;
            s.decoded++;
            if (!vf->ShowFrame)
               continue;
         }
         if (FAILED(d12v_dec_crc(&d, layer, buf, seg->Width, seg->Height, ten ? 2u : 1u, &got)))
            break;
         d12v_vdec_compare(&s, got == vf->Crc32, "frame=%u layer=%u%s crc=0x%08X want=0x%08X", i, layer,
                           vf->ShowExisting ? " show_existing" : "", got, vf->Crc32);
      }
      d12v_vdec_seg_end(it, &d, &s, broken);
      free(buf);
   }
   d12v_dec_close(&d);
}

static void
d12v_vdec_vp9_profile(D12V_CTX *c, uint32_t profile)
{
   D12V_VDEC_ITEM it;

   memset(&it, 0, sizeof(it));
   it.c = c;
   if (!d12v_vdec_start(c, profile == 2u ? &D3D12_VIDEO_DECODE_PROFILE_VP9_10BIT_PROFILE2 : &D3D12_VIDEO_DECODE_PROFILE_VP9,
                        D12V_EXP_UNIT_VDPU381))
      return;
   for (unsigned i = 0; i < VDV_VP9_SEGMENT_COUNT && !it.stop; i++)
      if (k_vdv_vp9_segments[i].Profile == profile)
         d12v_vp9_segment(&it, &k_vdv_vp9_segments[i]);
   d12v_vdec_item_end(&it);
}

static void
d12v_vdec_vp9(D12V_CTX *c)
{
   d12v_vdec_vp9_profile(c, 0u);
}

static void
d12v_vdec_vp9p2(D12V_CTX *c)
{
   d12v_vdec_vp9_profile(c, 2u);
}

/* ---- AV1（vdec_av1、vdec_av1_10bit） ------------------------------------------ */

typedef struct D12V_AV1_RUN {
   D12V_DEC *d;
   const VPDA1_SEG *seg;
   D12V_VDEC_SEG s;
   uint8_t *buf;
   int ten;
   uint32_t shown_w[D12V_DEC_LAYERS_VPX]; /* 每层最近一次写出的显示宽高 */
   uint32_t shown_h[D12V_DEC_LAYERS_VPX];
   uint32_t max_w, max_h;                 /* 预扫的最大尺寸 */
   char broken[200];
   int failed;                            /* 解码或读回失败（原因在会话里） */
} D12V_AV1_RUN;

/* 预扫：取这一段提交帧的最大宽高 */
static int
d12v_av1_max_visit(void *ctx, const VPDA1_ITEM *item, char *why, size_t cap)
{
   D12V_AV1_RUN *r = (D12V_AV1_RUN *)ctx;

   (void)why;
   (void)cap;
   if (item->Dx.Submit) {
      if (item->Dx.Pic.width > r->max_w)
         r->max_w = item->Dx.Pic.width;
      if (item->Dx.Pic.height > r->max_h)
         r->max_h = item->Dx.Pic.height;
   }
   return 1;
}

/* 读回一层、按显示宽高算 MD5，与向量头比 */
static int
d12v_av1_compare(D12V_AV1_RUN *r, const VPDA1_ITEM *item, uint32_t layer, uint32_t w, uint32_t h)
{
   char hex[VPA_MD5_HEX_BYTES];

   if (item->DisplayIndex >= r->seg->DisplayCount) {
      snprintf(r->broken, sizeof(r->broken), "frame %u: display index %u is outside the %u MD5 line(s)", item->Index,
               item->DisplayIndex, r->seg->DisplayCount);
      return 0;
   }
   if (FAILED(d12v_dec_read(r->d, layer, r->buf))) {
      r->failed = 1;
      return 0;
   }
   d12v_pure_av1_md5(r->buf, (size_t)r->d->lay.row_bytes[0], d12v_dec_uv(r->d, r->buf), (size_t)r->d->lay.row_bytes[1],
                     w, h, r->ten, hex);
   d12v_vdec_compare(&r->s, strcmp(hex, r->seg->Md5[item->DisplayIndex]) == 0, "frame=%u display=%u layer=%u md5=%s want=%s",
                     item->Index, item->DisplayIndex, layer, hex, r->seg->Md5[item->DisplayIndex]);
   return 1;
}

/* Vpda1Walk 的回调：show_existing_frame 读所指层；其余提交，显示帧读回比 MD5 */
static int
d12v_av1_visit(void *ctx, const VPDA1_ITEM *item, char *why, size_t cap)
{
   D12V_AV1_RUN *r = (D12V_AV1_RUN *)ctx;
   const uint32_t layer = item->Dx.Surface;
   D12V_DEC_FRAME f;

   (void)why;
   (void)cap;
   if (layer >= r->d->layers) {
      snprintf(r->broken, sizeof(r->broken), "frame %u: texture index %u is outside the %u layers", item->Index, layer,
               r->d->layers);
      return 0;
   }
   if (!item->Dx.Submit) {
      if (r->shown_w[layer] == 0) {
         snprintf(r->broken, sizeof(r->broken), "frame %u: show_existing_frame points at layer %u, which has no output",
                  item->Index, layer);
         return 0;
      }
      return d12v_av1_compare(r, item, layer, r->shown_w[layer], r->shown_h[layer]);
   }
   memset(&f, 0, sizeof(f));
   f.pic = &item->Dx.Pic;
   f.pic_bytes = (UINT)sizeof(item->Dx.Pic);
   f.slices = item->Dx.Tile;
   f.slice_bytes = (UINT)(item->Dx.TileCount * sizeof(DXVA_Tile_AV1));
   f.stream = item->Stream;
   f.stream_bytes = item->StreamBytes;
   f.layer = layer;
   if (FAILED(d12v_dec_frame(r->d, &f))) {
      r->failed = 1;
      return 0;
   }
   r->s.decoded++;
   r->shown_w[layer] = item->Dx.Pic.width;
   r->shown_h[layer] = item->Dx.Pic.height;
   if (!item->Display)
      return 1;
   return d12v_av1_compare(r, item, layer, item->Dx.Pic.width, item->Dx.Pic.height);
}

static void
d12v_av1_segment(D12V_VDEC_ITEM *it, const VDVA1_SEGMENT *b)
{
   VPDA1_SEG seg;
   D12V_AV1_RUN r;
   D12V_DEC d;
   size_t cap = 0;
   char why[320];
   int rc;

   if (d12v_vdec_vendor_skip(it, b->Name))
      return;
   memset(&seg, 0, sizeof(seg));
   seg.Name = b->Name;
   seg.Width = b->Width;
   seg.Height = b->Height;
   seg.BitDepth = b->BitDepth;
   seg.FrameCount = b->FrameCount;
   seg.DisplayCount = b->DisplayCount;
   seg.Ivf = b->Ivf;
   seg.IvfBytes = b->IvfBytes;
   seg.UnitBytes = b->UnitBytes;
   seg.Md5 = b->Md5;
   memset(&r, 0, sizeof(r));
   r.seg = &seg;
   r.s.name = b->Name;
   r.ten = b->BitDepth >= 10u;
   for (uint32_t i = 0; i < b->FrameCount; i++)
      if (b->UnitBytes[i] > cap)
         cap = b->UnitBytes[i];
   why[0] = '\0';
   if (!Vpda1Walk(&seg, d12v_av1_max_visit, &r, why, sizeof(why)) || r.max_w == 0 || r.max_h == 0) {
      memset(&d, 0, sizeof(d));
      d.width = b->Width;
      d.height = b->Height;
      d.fmt = r.ten ? DXGI_FORMAT_P010 : DXGI_FORMAT_NV12;
      snprintf(r.broken, sizeof(r.broken), "pre-scan failed: %s (max %ux%u)", why, r.max_w, r.max_h);
      d12v_vdec_seg_end(it, &d, &r.s, r.broken);
      return;
   }
   rc = d12v_dec_open(it->c, &D3D12_VIDEO_DECODE_PROFILE_AV1_PROFILE0, r.ten ? DXGI_FORMAT_P010 : DXGI_FORMAT_NV12,
                      r.max_w, r.max_h, D12V_DEC_LAYERS_VPX, cap + 16u, &d);
   if (d12v_vdec_opened(it, &d, rc, b->Name)) {
      r.d = &d;
      r.buf = (uint8_t *)malloc((size_t)d.lay.packed_bytes);
      why[0] = '\0';
      if (r.buf == NULL)
         snprintf(r.broken, sizeof(r.broken), "out of memory for the readback");
      else if (!Vpda1Walk(&seg, d12v_av1_visit, &r, why, sizeof(why)) && r.broken[0] == '\0')
         snprintf(r.broken, sizeof(r.broken), "%s", why);
      d12v_vdec_seg_end(it, &d, &r.s, r.broken[0] != '\0' ? r.broken : NULL);
      free(r.buf);
   }
   d12v_dec_close(&d);
}

static void
d12v_vdec_av1_depth(D12V_CTX *c, uint32_t depth)
{
   D12V_VDEC_ITEM it;

   memset(&it, 0, sizeof(it));
   it.c = c;
   if (!d12v_vdec_start(c, &D3D12_VIDEO_DECODE_PROFILE_AV1_PROFILE0, D12V_EXP_AV1))
      return;
   for (unsigned i = 0; i < VDVA1_SEGMENT_COUNT && !it.stop; i++)
      if (k_vdva1_segments[i].BitDepth == depth)
         d12v_av1_segment(&it, &k_vdva1_segments[i]);
   d12v_vdec_item_end(&it);
}

static void
d12v_vdec_av1(D12V_CTX *c)
{
   d12v_vdec_av1_depth(c, 8u);
}

static void
d12v_vdec_av1_10bit(D12V_CTX *c)
{
   d12v_vdec_av1_depth(c, 10u);
}

static const D12V_SUBTEST d12v_vdec_tests[] = {
   { "vdec_h264", d12v_vdec_h264 },
   { "vdec_hevc", d12v_vdec_hevc },
   { "vdec_hevc10", d12v_vdec_hevc10 },
   { "vdec_vp9", d12v_vdec_vp9 },
   { "vdec_vp9p2", d12v_vdec_vp9p2 },
   { "vdec_av1", d12v_vdec_av1 },
   { "vdec_av1_10bit", d12v_vdec_av1_10bit },
   { "vdec_offset", d12v_vdec_offset },
};

static const D12V_GROUP d12v_vdec_group = {
   "-vdec",
   d12v_vdec_tests,
   (unsigned)(sizeof(d12v_vdec_tests) / sizeof(d12v_vdec_tests[0])),
};

#endif /* D3D12PROBE_VDEC_H */
