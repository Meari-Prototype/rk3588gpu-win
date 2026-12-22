/*
 * d3d12probe_vleg.h —— -vdeclegacy 与 -vdecjpeg：旧格式与 JPEG 的 D3D12 解码
 * （模块文档 docs\video\testing\d3d12probe-video\）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：VID-TEST-D12V
 *
 * 本文件是 d3d12probe.c 的一部分，在 d3d12probe_vdec.h 之后被包含，不单独编译。全部离屏：
 * 解码输出读回比对，不建窗口，不在屏幕上绘制。
 *
 * 两组都经 D3D12 视频接口解 vdecprobe 内置的同一批码流：
 *   - -vdeclegacy：MPEG-2、MPEG-1、MPEG-1/2、MPEG-4 Part 2 的 Simple 与 Advanced Simple
 *     五种 profile 的九次运行（vdecprobe 的 -mpeg2、-mpeg1、-mpeg4 三组合起来的同一张
 *     运行表）与 VP8 的十八段（-vp8 组）。
 *   - -vdecjpeg：MJPEG 与 JPEG 六个 profile 的十张内置图（按图的采样选 MJPEG 的 profile），
 *     另有一张经 JPEG_VLD_420、一张 4:2:2 以 YUY2 输出（-d3d11jpeg 的同一组图）。
 *
 * 宿主一侧的解析与参照只包含、不改：MPEG-1/2 与 MPEG-4 的遍历、DXVA 填写与输出比对在
 * vdecprobe_mpeg2.h、vdecprobe_mpeg4.h 与两份向量头；VP8 的帧头解析、DXVA 填写与
 * I420 的 MD5 在 vdecprobe_vp8.h 的纯逻辑前半（定义 VDECPROBE_VP8_PURE）与
 * vdecprobe_vp8_vectors.h；JPEG 的标记走读在 vdecprobe_jpeg.h 的纯逻辑段（定义
 * VDECPROBE_JPEG_PURE），WIC 参照另定义 VDECPROBE_JPEG_WIC 编入。WIC 只经 COM 接口调用，
 * 链接时只要 ole32。
 *
 * 判据与 vdecprobe 的同名组相同：
 *   - MPEG-1/2 与 MPEG-4 每幅图像解进纹理数组里与 DXVA 表面号相同的那一层。完成一帧的
 *     图像读回后与参照解码器比：每个 16x16 亮度块与 8x8 色度块的样本和与参照之差不超过块内
 *     样本数的 2 倍（VlmCheck；CRC32 相同时另记逐位相同）。MPEG-4 的 N-VOP 也交，输出应
 *     等于前向参考。
 *   - VP8 每个显示帧读回后按 I420 的 Y、U、V 平面依次算 MD5，与 libvpx 的 .md5 相同。
 *   - JPEG 每张图读回后对 WIC 的平面 Y/Cb/Cr 参照算亮度与色度的 PSNR，两者都不低于
 *     40 dB（VPJ_PSNR_MIN）；单分量的图另核读回的色度全为 0x80。YUY2 的输出没有直接提交
 *     一侧可对照，亮度对 WIC 的 Y；色度按每 2 行取平均换到 4:2:0 的大小后对 WIC 的同尺寸
 *     色度（WIC 把 4:2:2 的原采样色度换到 4:2:0 时正是每 2 行的平均）。
 *   - 每帧（每图）一行 INFO 写出 crc（或 md5、PSNR），供与 vdecprobe 的同名组逐帧对照。
 *
 * profile 报没报按节点元数据推（KMTQAITYPE_NODEMETADATA 的 FriendlyName）：有名为
 * "VDPU121" 的节点时期望报出旧格式六行（五个 MPEG 与 VP8），有 "RKJPEGD" 时期望报出 JPEG
 * 六行；没有节点时各项 SKIP，有节点而不报判 FAIL，读不到元数据时不判。D3D12 没有单独的
 * MPEG-1 profile，计划里那一行的 GUID 是 DXVA 的 MPEG1_VLD，本驱动在 D3D12 一侧不报告；MPEG-1 的
 * 码流经 MPEG1_AND_MPEG2 解码。
 *
 * 作业计数读一次 Escape 0xE08 VIDEO_STATE（公开级、只读，驱动头 rk3588gpu_wddm.h 的信封
 * 与 rkgpu_video_state）：-vdeclegacy 判 VDPU121 一段的 LegDone 增量不少于提交的作业数、
 * LegFail 与 LegTimeout 不变；-vdecjpeg 判 rkjpegd 一段的 JpgDone 增量等于图数。0xE08
 * 不带 hDevice 即可发送（码表属性只有 GUEST），另开一个本适配器的 KMT 句柄读它。
 */
#ifndef D3D12PROBE_VLEG_H
#define D3D12PROBE_VLEG_H

#include "../vdecprobe/vdecprobe_av1.h"          /* VP8 的 MD5 口径（VPA_MD5、VpaMd5*） */
#include "../vdecprobe/vdecprobe_mpeg2.h"        /* MPEG-1/2 的遍历、DXVA 填写与输出比对 */
#include "../vdecprobe/vdecprobe_mpeg4.h"        /* MPEG-4 Part 2 的遍历与 DXVA 填写 */
/* MPEG-1/2 的向量头另带一份生成期用的 PSNR 函数（Mpeg2Psnr），本组用不到；按 vdecprobe_vp.h
 * 的同一做法关掉 clang 的未用函数警告（构建以 /W4 /WX 进行）。 */
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#endif
#include "../vdecprobe/vdecprobe_mpeg2_vectors.h" /* MPEG-1/2 的五段内置码流与期望值 */
#if defined(__clang__)
#pragma clang diagnostic pop
#endif
#include "../vdecprobe/vdecprobe_mpeg4_vectors.h" /* MPEG-4 的两段内置码流与期望值 */
#define VDECPROBE_VP8_PURE
#include "../vdecprobe/vdecprobe_vp8.h"          /* VP8 的帧头解析、DXVA 填写与 I420 的 MD5 */
#undef VDECPROBE_VP8_PURE
#define VDECPROBE_JPEG_PURE
#define VDECPROBE_JPEG_WIC
#include "../vdecprobe/vdecprobe_jpeg.h"         /* JPEG 的标记走读、WIC 参照与 PSNR 口径 */
#undef VDECPROBE_JPEG_WIC
#undef VDECPROBE_JPEG_PURE
/* Escape 0xE08 的信封、rkgpu_video_state 与节点名由 d3d12probe_video.h 包含驱动头 rk3588gpu_wddm.h 给出 */

/* ---- 旧格式与 JPEG 的 profile 与名字 --------------------------------------------- */

/* 旧格式的六行：五个 MPEG profile 与 VP8。名字与驱动日志、VideoCaps.h 的 profile 表同字。 */
typedef struct D12V_LEG_PROFILE {
   const GUID *profile;
   const char *name;
} D12V_LEG_PROFILE;

static const D12V_LEG_PROFILE d12v_leg_profiles[6] = {
   { &D3D12_VIDEO_DECODE_PROFILE_MPEG2, "MPEG-2" },
   { &d12v_profile_mpeg1_vld, "MPEG-1" },
   { &D3D12_VIDEO_DECODE_PROFILE_MPEG1_AND_MPEG2, "MPEG-2 and 1" },
   { &D3D12_VIDEO_DECODE_PROFILE_MPEG4PT2_SIMPLE, "MPEG-4 Part 2 Simple" },
   { &D3D12_VIDEO_DECODE_PROFILE_MPEG4PT2_ADVSIMPLE_NOGMC, "MPEG-4 Part 2 Advanced Simple" },
   { &D3D12_VIDEO_DECODE_PROFILE_VP8, "VP8" },
};

/* JPEG 的六行：MJPEG 与 JPEG 的 4:2:0、4:2:2、4:4:4，按驱动报出的次序。Sampling 是这一行
 * 能解出的采样（0 = 4:2:0、1 = 4:2:2、2 = 4:4:4）。 */
typedef struct D12V_JPG_PROFILE {
   const GUID *profile;
   const char *name;
   unsigned sampling;
} D12V_JPG_PROFILE;

static const D12V_JPG_PROFILE d12v_jpg_profiles[6] = {
   { &D3D12_VIDEO_DECODE_PROFILE_MJPEG_VLD_420, "MJPEG 4:2:0", 0u },
   { &D3D12_VIDEO_DECODE_PROFILE_MJPEG_VLD_422, "MJPEG 4:2:2", 1u },
   { &D3D12_VIDEO_DECODE_PROFILE_MJPEG_VLD_444, "MJPEG 4:4:4", 2u },
   { &D3D12_VIDEO_DECODE_PROFILE_JPEG_VLD_420, "JPEG 4:2:0", 0u },
   { &D3D12_VIDEO_DECODE_PROFILE_JPEG_VLD_422, "JPEG 4:2:2", 1u },
   { &D3D12_VIDEO_DECODE_PROFILE_JPEG_VLD_444, "JPEG 4:4:4", 2u },
};

/* 本驱动是否应报告这个 profile：所在单元有节点时报告，MPEG-1 除外（D3D12 未定义它，始终不报告）。 */
static int
d12v_leg_want(const GUID *profile, UINT node)
{
   return node != 0u && !d12v_pure_guid_eq(profile, &d12v_profile_mpeg1_vld);
}

/* profile 的名字：本文件的表在前（含 D3D12 没有的 MPEG1_VLD），其余取探针的名字表。 */
static const char *
d12v_leg_name(const GUID *g)
{
   for (unsigned i = 0; i < 6u; i++)
      if (d12v_pure_guid_eq(g, d12v_leg_profiles[i].profile))
         return d12v_leg_profiles[i].name;
   for (unsigned i = 0; i < 6u; i++)
      if (d12v_pure_guid_eq(g, d12v_jpg_profiles[i].profile))
         return d12v_jpg_profiles[i].name;
   {
      const char *n = d12v_pure_profile_name(g);

      return n != NULL ? n : "unknown";
   }
}

/* ---- 本适配器的 KMT 读数：节点名与 0xE08 的作业计数 ------------------------------ */

/* 一组运行期间的读数。idx 是适配器序号；换了适配器就在第一次取用时重开。before 是这一组
 * 开始时的 VIDEO_STATE，jobs 是这一组成功提交的作业数（N-VOP 不起作业，不计）。 */
typedef struct D12V_LEG_KMT {
   unsigned idx;
   int opened;
   D3DKMT_HANDLE adapter;
   ULONG open_st;
   ULONG type_st;
   int own;
   int node_readable;
   UINT leg_node;
   UINT jpg_node;
   int before_ok;
   rkgpu_video_state before;
   char state_why[160];
   unsigned jobs;
} D12V_LEG_KMT;

static D12V_LEG_KMT g_d12v_vleg; /* -vdeclegacy 的读数 */
static D12V_LEG_KMT g_d12v_vjpg; /* -vdecjpeg 的读数 */

static void
d12v_leg_kmt_close(D12V_LEG_KMT *k)
{
   if (k->opened) {
      D3DKMT_CLOSEADAPTER ca;

      memset(&ca, 0, sizeof(ca));
      ca.hAdapter = k->adapter;
      (void)D3DKMTCloseAdapter(&ca);
   }
   memset(k, 0, sizeof(*k));
}

/* 取当前适配器的读数（第一次取用时打开、查一次节点名与 VIDEO_STATE）。 */
static D12V_LEG_KMT *
d12v_leg_kmt(D12V_CTX *c, D12V_LEG_KMT *k)
{
   D3DKMT_OPENADAPTERFROMLUID oa;
   D3DKMT_ADAPTERTYPE at;
   D3DKMT_QUERYADAPTERINFO q;
   NTSTATUS st;
   uint32_t bits = 0;
   D12V_UNITS u;

   if (k->idx == c->idx)
      return k;
   d12v_leg_kmt_close(k);
   k->idx = c->idx;
   memset(&oa, 0, sizeof(oa));
   oa.AdapterLuid = c->ad->luid;
   st = D3DKMTOpenAdapterFromLuid(&oa);
   if (st != 0) {
      k->open_st = (ULONG)st;
      return k;
   }
   k->adapter = oa.hAdapter;
   k->opened = 1;
   memset(&at, 0, sizeof(at));
   memset(&q, 0, sizeof(q));
   q.hAdapter = k->adapter;
   q.Type = KMTQAITYPE_ADAPTERTYPE;
   q.pPrivateDriverData = &at;
   q.PrivateDriverDataSize = (UINT)sizeof(at);
   st = D3DKMTQueryAdapterInfo(&q);
   k->type_st = (ULONG)st;
   if (st == 0)
      bits = (uint32_t)at.Value;
   k->own = d12v_pure_own_adapter(c->ad->desc, c->ad->ven, st == 0, bits);
   /* 节点表与 VIDEO_STATE 按 d3d12probe_video.h 的同一函数读（节点 0 查得到 = 元数据可读；
    * 节点 1～31 里按名字找各单元）。before 用于本组的作业计数，另读一次以取本组开始时的值。 */
   d12v_kmt_units(k->adapter, &u);
   k->node_readable = u.readable;
   k->leg_node = u.vdpu121;
   k->jpg_node = u.rkjpegd;
   k->before_ok = d12v_kmt_video_state(k->adapter, &k->before, k->state_why, sizeof(k->state_why));
   return k;
}

/* 一项开始之前的公共判定：开 KMT、按节点与报没报定结论。返回 1 = 解这一项。
 * node 为 1 取 VDPU121 的节点、2 取 RKJPEGD 的。 */
static int
d12v_leg_start(D12V_CTX *c, D12V_LEG_KMT *k, const GUID *profile, int node)
{
   const char *pname = d12v_leg_name(profile);
   const UINT mine = (node == 1) ? k->leg_node : k->jpg_node;
   int reported;

   if (!k->opened) {
      d12v_line(c, "adapter KMT open nt=0x%08lx", (unsigned long)k->open_st);
      d12v_skip(c, "reason=kmt_adapter hr=0x%08lx", (unsigned long)k->open_st);
      return 0;
   }
   reported = d12v_vdec_profile_reported(c, profile);
   if (reported < 0)
      return 0; /* 查询失败，已按被拒记下 */
   if (c->own && k->node_readable && reported != d12v_leg_want(profile, mine)) {
      d12v_line(c, "profile=%s reported=%d node=%u", pname, reported, mine);
      d12v_own(c, 0, "profile=%s reported=%d want=%d (the %s node is %u)", pname, reported, d12v_leg_want(profile, mine),
               node == 1 ? "VDPU121" : "RKJPEGD", mine);
      return 0;
   }
   if (!reported) {
      d12v_line(c, "profile=%s reported=0", pname);
      d12v_skip(c, "reason=profile_not_reported profile=%s", pname);
      return 0;
   }
   if (mine == 0u) {
      d12v_line(c, "profile=%s reported=%d node=0", pname, reported);
      d12v_skip(c, "reason=%s", node == 1 ? "no_vdpu121_node" : "no_rkjpegd_node");
      return 0;
   }
   d12v_line(c, "profile=%s reported=%d node=%u", pname, reported, mine);
   return 1;
}

/* 一组结束时判作业计数：Done 的增量（legacy 为不少于提交的作业数，JPEG 为等于图数）、
 * Fail 与 Timeout 不变。读数不可用时不判，打 SKIP。 */
static void
d12v_leg_counters(D12V_CTX *c, D12V_LEG_KMT *k, int node)
{
   rkgpu_video_state after;
   char why[160];
   uint32_t done_b, done_a, fail_b, fail_a, tmo_b, tmo_a;
   const char *unit = node == 1 ? "Leg" : "Jpg";

   if (!k->opened) {
      d12v_skip(c, "reason=kmt_adapter hr=0x%08lx", (unsigned long)k->open_st);
      return;
   }
   if (!k->node_readable) {
      d12v_line(c, "node metadata is not readable type_st=0x%08lx", (unsigned long)k->type_st);
      d12v_skip(c, "reason=node_metadata_unreadable");
      return;
   }
   if ((node == 1 ? k->leg_node : k->jpg_node) == 0u) {
      d12v_skip(c, "reason=%s", node == 1 ? "no_vdpu121_node" : "no_rkjpegd_node");
      return;
   }
   if (!k->before_ok) {
      d12v_line(c, "%s", k->state_why);
      d12v_skip(c, "reason=video_state_unreadable");
      return;
   }
   if (!d12v_kmt_video_state(k->adapter, &after, why, sizeof(why))) {
      d12v_line(c, "%s", why);
      d12v_skip(c, "reason=video_state_unreadable");
      return;
   }
   if (node == 1) {
      done_b = k->before.LegDone;
      done_a = after.LegDone;
      fail_b = k->before.LegFail;
      fail_a = after.LegFail;
      tmo_b = k->before.LegTimeout;
      tmo_a = after.LegTimeout;
   } else {
      done_b = k->before.JpgDone;
      done_a = after.JpgDone;
      fail_b = k->before.JpgFail;
      fail_a = after.JpgFail;
      tmo_b = k->before.JpgTimeout;
      tmo_a = after.JpgTimeout;
   }
   d12v_line(c, "counters=%s version=%u %sDone %u->%u %sFail %u->%u %sTimeout %u->%u jobs=%u", unit,
             (unsigned)after.Version, unit, (unsigned)done_b, (unsigned)done_a, unit, (unsigned)fail_b,
             (unsigned)fail_a, unit, (unsigned)tmo_b, (unsigned)tmo_a, (unsigned)k->jobs);
   if (done_a < done_b || fail_a != fail_b || tmo_a != tmo_b ||
       (node == 1 ? (done_a - done_b < k->jobs) : (done_a - done_b != k->jobs))) {
      d12v_fail(c, "driver_value %sDone %u->%u (%u job(s) submitted), %sFail %u->%u, %sTimeout %u->%u", unit,
                (unsigned)done_b, (unsigned)done_a, (unsigned)k->jobs, unit, (unsigned)fail_b, (unsigned)fail_a, unit,
                (unsigned)tmo_b, (unsigned)tmo_a);
      return;
   }
}

/* ---- JPEG 的一帧 ---------------------------------------------------------------- */

/* 一帧 JPEG 的帧参数：图像参数必有，量化矩阵（码流有 DQT 时）与霍夫曼表（码流有 DHT 时）可缺。 */
typedef struct D12V_JPG_FRAME {
   const void *pic;
   UINT pic_bytes;
   const void *qm;
   UINT qm_bytes;
   const void *huff;
   UINT huff_bytes;
   const uint8_t *stream;
   UINT stream_bytes;
   UINT64 offset;
} D12V_JPG_FRAME;

/* 录一帧 JPEG：码流 COMMON → VIDEO_DECODE_READ，输出层两个平面（或唯一平面）
 * COMMON → VIDEO_DECODE_WRITE；帧参数依次是图像参数、量化矩阵、霍夫曼表，没有片控制；
 * JPEG 没有参考帧，参考帧表为空；DecodeFrame 之后全部转回 COMMON。 */
static void
d12v_jpg_record(D12V_DEC *d, const D12V_JPG_FRAME *f)
{
   D3D12_RESOURCE_BARRIER b[1 + D12V_MAX_PLANES];
   D3D12_VIDEO_DECODE_INPUT_STREAM_ARGUMENTS in;
   D3D12_VIDEO_DECODE_OUTPUT_STREAM_ARGUMENTS out;
   unsigned nb = 0;

   memset(&b[0], 0, sizeof(b[0]));
   b[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
   b[0].Transition.pResource = d->stream;
   b[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
   b[0].Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
   b[0].Transition.StateAfter = D3D12_RESOURCE_STATE_VIDEO_DECODE_READ;
   nb = 1u + d12v_dec_layer_barriers(d, 0u, D3D12_RESOURCE_STATE_VIDEO_DECODE_WRITE, 1, &b[1]);
   d->dq.dec->lpVtbl->ResourceBarrier(d->dq.dec, nb, b);

   memset(&in, 0, sizeof(in));
   in.FrameArguments[in.NumFrameArguments].Type = D3D12_VIDEO_DECODE_ARGUMENT_TYPE_PICTURE_PARAMETERS;
   in.FrameArguments[in.NumFrameArguments].Size = f->pic_bytes;
   in.FrameArguments[in.NumFrameArguments].pData = (void *)f->pic;
   in.NumFrameArguments++;
   if (f->qm != NULL) {
      in.FrameArguments[in.NumFrameArguments].Type = D3D12_VIDEO_DECODE_ARGUMENT_TYPE_INVERSE_QUANTIZATION_MATRIX;
      in.FrameArguments[in.NumFrameArguments].Size = f->qm_bytes;
      in.FrameArguments[in.NumFrameArguments].pData = (void *)f->qm;
      in.NumFrameArguments++;
   }
   if (f->huff != NULL) {
      in.FrameArguments[in.NumFrameArguments].Type = D3D12_VIDEO_DECODE_ARGUMENT_TYPE_HUFFMAN_TABLE;
      in.FrameArguments[in.NumFrameArguments].Size = f->huff_bytes;
      in.FrameArguments[in.NumFrameArguments].pData = (void *)f->huff;
      in.NumFrameArguments++;
   }
   in.CompressedBitstream.pBuffer = d->stream;
   in.CompressedBitstream.Offset = f->offset;
   in.CompressedBitstream.Size = f->stream_bytes;
   in.pHeap = d->heap;
   memset(&out, 0, sizeof(out));
   out.pOutputTexture2D = d->tex.res;
   out.OutputSubresource = d12v_pure_subresource(0u, 0u, 0u, 1u, d->layers);
   out.ConversionArguments.Enable = FALSE;
   d->dq.dec->lpVtbl->DecodeFrame(d->dq.dec, d->dec, &out, &in);

   for (unsigned i = 0; i < nb; i++) {
      const D3D12_RESOURCE_STATES s = b[i].Transition.StateBefore;

      b[i].Transition.StateBefore = b[i].Transition.StateAfter;
      b[i].Transition.StateAfter = s;
   }
   d->dq.dec->lpVtbl->ResourceBarrier(d->dq.dec, nb, b);
}

/* 解一帧 JPEG：拷码流、录、执行、等栅栏 */
static HRESULT
d12v_jpg_frame(D12V_DEC *d, const D12V_JPG_FRAME *f)
{
   HRESULT hr;

   hr = d12v_dec_stage(d, f->stream, f->stream_bytes, f->offset);
   if (SUCCEEDED(hr))
      hr = d12v_dec_begin(d);
   if (FAILED(hr))
      return hr;
   d12v_jpg_record(d, f);
   return d12v_dec_end(d);
}

/* 读回第 layer 层并填 VLM 的可见区（8 位；本组只解 NV12）。 */
static HRESULT
d12v_leg_view(D12V_DEC *d, UINT layer, uint8_t *buf, UINT w, UINT h, VLM_VIEW *v)
{
   const HRESULT hr = d12v_dec_read(d, layer, buf);

   if (FAILED(hr))
      return hr;
   v->Y = buf;
   v->YPitch = (uint32_t)d->lay.row_bytes[0];
   v->Uv = d12v_dec_uv(d, buf);
   v->UvPitch = (uint32_t)d->lay.row_bytes[1];
   v->Width = w;
   v->Height = h;
   return S_OK;
}

/* ---- MPEG-1/2 与 MPEG-4 的运行 -------------------------------------------------- */

/* 一次运行：段名（也作项名的后半）、段名（向量表里的）、格式与 profile。 */
typedef struct D12V_LEG_RUN {
   const char *item;   /* 项名去掉 "vleg_" 之后的部分 */
   const char *seg;    /* k_vlm2_segments / k_vlm4_segments 里的段名 */
   int mpeg4;          /* 0 = MPEG-1/2，1 = MPEG-4 Part 2 */
   const GUID *profile;
} D12V_LEG_RUN;

/* 九次运行，段与 vdecprobe 的 -mpeg2、-mpeg1、-mpeg4 三组相同。mpeg1-japad 在这里经
 * MPEG1_AND_MPEG2 解码；mpeg1-zelda 使用 MPEG-1 的 profile，本驱动不报告它，按未报告记为 SKIP。 */
static const D12V_LEG_RUN d12v_leg_runs[9] = {
   { "mpeg2-matrixbench", "mpeg2-matrixbench", 0, &D3D12_VIDEO_DECODE_PROFILE_MPEG2 },
   { "mpeg2-sony-ct3", "mpeg2-sony-ct3", 0, &D3D12_VIDEO_DECODE_PROFILE_MPEG2 },
   { "mpeg2-field", "mpeg2-field", 0, &D3D12_VIDEO_DECODE_PROFILE_MPEG2 },
   { "mpeg2-matrixbench-both", "mpeg2-matrixbench", 0, &D3D12_VIDEO_DECODE_PROFILE_MPEG1_AND_MPEG2 },
   { "mpeg1-zelda", "mpeg1-zelda", 0, &d12v_profile_mpeg1_vld },
   { "mpeg1-japad", "mpeg1-japad", 0, &D3D12_VIDEO_DECODE_PROFILE_MPEG1_AND_MPEG2 },
   { "mpeg1-zelda-both", "mpeg1-zelda", 0, &D3D12_VIDEO_DECODE_PROFILE_MPEG1_AND_MPEG2 },
   { "mpeg4-demo", "mpeg4-demo", 1, &D3D12_VIDEO_DECODE_PROFILE_MPEG4PT2_SIMPLE },
   { "mpeg4-packed", "mpeg4-packed", 1, &D3D12_VIDEO_DECODE_PROFILE_MPEG4PT2_ADVSIMPLE_NOGMC },
};

/* MPEG-4 的码流缓冲按 128 字节的整数倍交、尾部补 0（DXVA 的 MPEG-4 VLD 规范第 5 节）。
 * 内置码流里最长的 VOP 约 34 KB。 */
#define D12V_LEG_PAD_UNIT 128u
#define D12V_LEG_PAD_CAP  (256u * 1024u)
static uint8_t g_d12v_leg_pad[D12V_LEG_PAD_CAP];
static VLM2_PIC g_d12v_leg_pic2; /* 一幅 MPEG-1/2 图像（片表约 12 KiB，放静态区） */

/* D3D12 运行时在 DecodeFrame 里核对 MPEG-2 与 MPEG-4 Part 2 图像参数中的后处理项：去块输出号
 * 不是 DXVA_INVALID_PICTURE_INDEX（0xFFFF），或去块、去振铃、动态范围缩减、OBMC、BinPB、
 * unPicPostProc 任一项置位时判为"要求后处理"，这一帧不交给驱动，关命令表返回 E_INVALIDARG。
 * 公共宿主（vdecprobe_mpeg2.h、vdecprobe_mpeg4.h）按 D3D11 一路的写法填 0 或表面号，D3D11 能解；
 * D3D12 一路交出之前按 D3D11On12 改写同一结构的做法清这几项
 * [参考: ext-src/D3D12TranslationLayer/src/VideoDecode.cpp:697-728]。驱动不读这几项。 */
#define D12V_LEG_INVALID_PICTURE_INDEX 0xFFFFu

static void
d12v_leg_d3d12_pp2(DXVA_PictureParameters *pp)
{
   pp->wDeblockedPictureIndex = (WORD)D12V_LEG_INVALID_PICTURE_INDEX;
   pp->bPicDeblocked = (BYTE)(pp->bPicDeblocked & ~0x2Cu);
   pp->bPicOBMC = 0u;
   pp->bPicBinPB = 0u;
}

static void
d12v_leg_d3d12_pp4(DXVA_PicParams_MPEG4_PART2 *pp)
{
   pp->wDeblockedPictureIndex = (WORD)D12V_LEG_INVALID_PICTURE_INDEX;
   pp->unPicPostProc = 0u;
}

static const VLM2_VEC_SEGMENT *
d12v_leg_seg2(const char *name)
{
   for (uint32_t i = 0; i < VLM2_SEGMENT_COUNT; i++)
      if (strcmp(k_vlm2_segments[i].Name, name) == 0)
         return &k_vlm2_segments[i];
   return NULL;
}

static const VLM4_VEC_SEGMENT *
d12v_leg_seg4(const char *name)
{
   for (uint32_t i = 0; i < VLM4_SEGMENT_COUNT; i++)
      if (strcmp(k_vlm4_segments[i].Name, name) == 0)
         return &k_vlm4_segments[i];
   return NULL;
}

/* 一次 MPEG-1/2 运行：先走一遍取最长的一幅码流（顺带核对宿主走读与向量表一致），再解每一幅
 * 图像。段末按 -vdec 的同一判据写一行明细与一行 TEST。 */
static void
d12v_leg_m2(D12V_LEG_KMT *k, D12V_CTX *c, const D12V_LEG_RUN *run, const VLM2_VEC_SEGMENT *s)
{
   D12V_VDEC_ITEM it;
   D12V_VDEC_SEG st;
   D12V_DEC d;
   VLM2_WALK w;
   uint8_t *buf = NULL;
   uint32_t stream_max = 0;
   uint32_t pictures = 0;
   char why[300];
   int rc;

   memset(&it, 0, sizeof(it));
   it.c = c;
   memset(&st, 0, sizeof(st));
   st.name = run->item;
   memset(&d, 0, sizeof(d));
   d.width = s->Width;
   d.height = s->Height;
   d.fmt = DXGI_FORMAT_NV12;
   why[0] = '\0';
   Vlm2WalkInit(&w, s->Es, s->EsBytes);
   while ((rc = Vlm2Next(&w, &g_d12v_leg_pic2, why, sizeof(why))) == 1) {
      const VLM2_VEC_PIC *e = (pictures < s->Pictures) ? &s->Pics[pictures] : NULL;

      if (e == NULL || e->Type != g_d12v_leg_pic2.Type || e->Skip != g_d12v_leg_pic2.Skip ||
          (uint32_t)e->Surface != (g_d12v_leg_pic2.Surface & 0xFFFFu) ||
          (uint32_t)e->Fwd != (uint32_t)g_d12v_leg_pic2.Pp.wForwardRefPictureIndex ||
          (uint32_t)e->Bwd != (uint32_t)g_d12v_leg_pic2.Pp.wBackwardRefPictureIndex ||
          e->Slices != g_d12v_leg_pic2.SliceCount || e->First != g_d12v_leg_pic2.StreamOffset ||
          e->Bytes != g_d12v_leg_pic2.StreamBytes || s->PicOut[pictures] != (uint16_t)g_d12v_leg_pic2.OutIndex) {
         snprintf(why, sizeof(why), "picture %u: the host walk differs from the vector table", (unsigned)pictures);
         rc = -1;
         break;
      }
      if (g_d12v_leg_pic2.StreamBytes > stream_max)
         stream_max = g_d12v_leg_pic2.StreamBytes;
      pictures++;
   }
   if (rc == 0 && (pictures != s->Pictures || w.OutCount != s->Frames)) {
      snprintf(why, sizeof(why), "the host walk found %u picture(s) and %u frame(s), the vector table has %u and %u",
               (unsigned)pictures, (unsigned)w.OutCount, (unsigned)s->Pictures, (unsigned)s->Frames);
      rc = -1;
   }
   if (rc < 0) {
      d12v_line(c, "segment=%s %s", run->item, why);
      d12v_fail(c, "segment=%s %s", run->item, why);
      return;
   }
   rc = d12v_dec_open(c, run->profile, DXGI_FORMAT_NV12, s->Width, s->Height, VLM_SURFACES, (uint64_t)stream_max + 16u,
                      &d);
   if (d12v_vdec_opened(&it, &d, rc, run->item)) {
      buf = (uint8_t *)malloc((size_t)d.lay.packed_bytes);
      if (buf == NULL) {
         d12v_line(c, "segment=%s out of memory for the %llu-byte readback", run->item,
                   (unsigned long long)d.lay.packed_bytes);
         d12v_fail(c, "segment=%s out of memory for the readback", run->item);
      }
      Vlm2WalkInit(&w, s->Es, s->EsBytes);
      while (buf != NULL && !it.stop && Vlm2Next(&w, &g_d12v_leg_pic2, why, sizeof(why)) == 1) {
         const VLM2_PIC *p = &g_d12v_leg_pic2;
         D12V_DEC_FRAME f;

         if (p->Skip != 0u) {
            d12v_line(c, "segment=%s picture=%u type=%c skipped: no forward reference in an open GOP", run->item,
                      (unsigned)p->Index, p->Type);
            continue;
         }
         d12v_line(c, "segment=%s picture=%u type=%c structure=%u second=%u surface=%u forward=0x%04X backward=0x%04X "
                      "slices=%u bytes=%u",
                   run->item, (unsigned)p->Index, p->Type, (unsigned)p->Structure, (unsigned)p->SecondField,
                   (unsigned)p->Surface, (unsigned)p->Pp.wForwardRefPictureIndex,
                   (unsigned)p->Pp.wBackwardRefPictureIndex, (unsigned)p->SliceCount, (unsigned)p->StreamBytes);
         d12v_leg_d3d12_pp2(&g_d12v_leg_pic2.Pp);
         memset(&f, 0, sizeof(f));
         f.pic = &p->Pp;
         f.pic_bytes = (UINT)sizeof(p->Pp);
         f.qm = &p->Qm;
         f.qm_bytes = (UINT)sizeof(p->Qm);
         f.slices = p->Slices;
         f.slice_bytes = (UINT)(p->SliceCount * sizeof(DXVA_SliceInfo));
         f.stream = s->Es + p->StreamOffset;
         f.stream_bytes = p->StreamBytes;
         f.layer = p->Surface;
         if (FAILED(d12v_dec_frame(&d, &f))) {
            it.stop = 1;
            break;
         }
         st.decoded++;
         if (k != NULL)
            k->jobs++;
         if (p->Done) {
            VLM_VIEW v;
            VLM_CHECK chk;
            char txt[400];

            if (FAILED(d12v_leg_view(&d, p->Surface, buf, s->Width, s->Height, &v)))
               break;
            VlmCheck(&v, s->Crc[p->OutIndex], &s->Sums[(size_t)p->OutIndex * VlmBlockCount(s->Width, s->Height)], &chk);
            VlmCheckText(&chk, s->Width, s->Height, s->Crc[p->OutIndex], txt, sizeof(txt));
            d12v_line(c, "segment=%s picture=%u frame=%u surface=%u %s", run->item, (unsigned)p->Index,
                      (unsigned)p->OutIndex, (unsigned)p->Surface, txt);
            d12v_vdec_compare(&st, chk.Close, "picture=%u surface=%u %s", (unsigned)p->Index, (unsigned)p->Surface, txt);
         } else {
            d12v_line(c, "segment=%s picture=%u first field: no output compared", run->item, (unsigned)p->Index);
         }
      }
      d12v_vdec_seg_end(&it, &d, &st, NULL);
      free(buf);
   }
   d12v_dec_close(&d);
}

/* 一次 MPEG-4 运行。N-VOP（vop_coded 为 0）也交，不起作业；输出应等于前向参考。 */
static void
d12v_leg_m4(D12V_LEG_KMT *k, D12V_CTX *c, const D12V_LEG_RUN *run, const VLM4_VEC_SEGMENT *s)
{
   D12V_VDEC_ITEM it;
   D12V_VDEC_SEG st;
   D12V_DEC d;
   VLM4_WALK w;
   VLM4_VOP vop;
   uint8_t *buf = NULL;
   uint32_t stream_max = 0;
   uint32_t vops = 0;
   char why[300];
   int rc;

   memset(&it, 0, sizeof(it));
   it.c = c;
   memset(&st, 0, sizeof(st));
   st.name = run->item;
   memset(&d, 0, sizeof(d));
   d.width = s->Width;
   d.height = s->Height;
   d.fmt = DXGI_FORMAT_NV12;
   why[0] = '\0';
   Vlm4WalkInit(&w, s->Es, s->EsBytes);
   while ((rc = Vlm4Next(&w, &vop, why, sizeof(why))) == 1) {
      const VLM4_VEC_VOP *e = (vops < s->Vops) ? &s->VopTable[vops] : NULL;

      if (e == NULL || e->Type != vop.Type || e->Coded != vop.Coded || e->Skip != vop.Skip ||
          (uint32_t)e->Surface != (vop.Surface & 0xFFFFu) ||
          (uint32_t)e->Fwd != (uint32_t)vop.Pp.wForwardRefPictureIndex ||
          (uint32_t)e->Bwd != (uint32_t)vop.Pp.wBackwardRefPictureIndex || e->Trb != vop.Trb || e->Trd != vop.Trd ||
          e->MbBit != vop.MbBit || e->Off != vop.VopOffset || e->Bytes != vop.VopBytes ||
          e->SameAs != (uint16_t)vop.SameAs || s->PicOut[vops] != (uint16_t)vop.OutIndex) {
         snprintf(why, sizeof(why), "VOP %u: the host walk differs from the vector table", (unsigned)vops);
         rc = -1;
         break;
      }
      if (vop.VopBytes > stream_max)
         stream_max = vop.VopBytes;
      vops++;
   }
   if (rc == 0 && (vops != s->Vops || w.OutCount != s->Frames)) {
      snprintf(why, sizeof(why), "the host walk found %u VOP(s) and %u frame(s), the vector table has %u and %u",
               (unsigned)vops, (unsigned)w.OutCount, (unsigned)s->Vops, (unsigned)s->Frames);
      rc = -1;
   }
   if (rc < 0) {
      d12v_line(c, "segment=%s %s", run->item, why);
      d12v_fail(c, "segment=%s %s", run->item, why);
      return;
   }
   if (stream_max > D12V_LEG_PAD_CAP - D12V_LEG_PAD_UNIT) {
      d12v_line(c, "segment=%s the longest VOP is %u bytes, more than the padded copy holds", run->item,
                (unsigned)stream_max);
      d12v_fail(c, "segment=%s the padded bitstream copy is too small", run->item);
      return;
   }
   rc = d12v_dec_open(c, run->profile, DXGI_FORMAT_NV12, s->Width, s->Height, VLM_SURFACES,
                      (uint64_t)((stream_max + D12V_LEG_PAD_UNIT - 1u) / D12V_LEG_PAD_UNIT * D12V_LEG_PAD_UNIT) + 16u, &d);
   if (d12v_vdec_opened(&it, &d, rc, run->item)) {
      buf = (uint8_t *)malloc((size_t)d.lay.packed_bytes);
      if (buf == NULL) {
         d12v_line(c, "segment=%s out of memory for the %llu-byte readback", run->item,
                   (unsigned long long)d.lay.packed_bytes);
         d12v_fail(c, "segment=%s out of memory for the readback", run->item);
      }
      Vlm4WalkInit(&w, s->Es, s->EsBytes);
      while (buf != NULL && !it.stop && Vlm4Next(&w, &vop, why, sizeof(why)) == 1) {
         const uint32_t surface = vop.Surface;
         uint32_t bytes;
         int done;

         if (vop.Coded != 0u && vop.Skip != 0u) {
            d12v_line(c, "segment=%s vop=%u type=%c B-VOP skipped: no two references or the TRB/TRD order does not hold",
                      run->item, (unsigned)vop.Index, vop.Type);
            continue;
         }
         bytes = vop.VopBytes;
         if (bytes > D12V_LEG_PAD_CAP - D12V_LEG_PAD_UNIT) {
            d12v_line(c, "segment=%s vop=%u %u bytes, more than the padded copy holds", run->item, (unsigned)vop.Index,
                      (unsigned)bytes);
            d12v_fail(c, "segment=%s the padded bitstream copy is too small", run->item);
            break;
         }
         memcpy(g_d12v_leg_pad, s->Es + vop.VopOffset, bytes);
         bytes = (bytes + D12V_LEG_PAD_UNIT - 1u) / D12V_LEG_PAD_UNIT * D12V_LEG_PAD_UNIT;
         memset(g_d12v_leg_pad + vop.VopBytes, 0, bytes - vop.VopBytes);
         if (vop.Coded == 0u) {
            d12v_line(c, "segment=%s vop=%u type=%c not-coded VOP: output frame %u is the forward reference (the driver "
                         "copies that buffer)",
                      run->item, (unsigned)vop.Index, vop.Type, (unsigned)vop.SameAs);
            done = (vop.SameAs != VLM_NOREF) ? 1 : 0;
         } else {
            d12v_line(c, "segment=%s vop=%u type=%c surface=%u forward=0x%04X backward=0x%04X trb=%u trd=%u bytes=%u",
                      run->item, (unsigned)vop.Index, vop.Type, (unsigned)surface,
                      (unsigned)vop.Pp.wForwardRefPictureIndex, (unsigned)vop.Pp.wBackwardRefPictureIndex,
                      (unsigned)vop.Trb, (unsigned)vop.Trd, (unsigned)vop.VopBytes);
            done = 1;
         }
         {
            D12V_DEC_FRAME f;

            d12v_leg_d3d12_pp4(&vop.Pp);
            memset(&f, 0, sizeof(f));
            f.pic = &vop.Pp;
            f.pic_bytes = (UINT)sizeof(vop.Pp);
            f.qm = (vop.HaveQm != 0u) ? &vop.Qm : NULL;
            f.qm_bytes = (UINT)sizeof(vop.Qm);
            f.slices = &vop.Slice;
            f.slice_bytes = (UINT)sizeof(vop.Slice);
            f.stream = g_d12v_leg_pad;
            f.stream_bytes = bytes;
            f.layer = surface;
            if (FAILED(d12v_dec_frame(&d, &f))) {
               it.stop = 1;
               break;
            }
         }
         st.decoded++;
         if (vop.Coded != 0u && k != NULL)
            k->jobs++;
         if (done) {
            const uint32_t out = (vop.Coded != 0u) ? vop.OutIndex : vop.SameAs;
            VLM_VIEW v;
            VLM_CHECK chk;
            char txt[400];

            if (FAILED(d12v_leg_view(&d, surface, buf, s->Width, s->Height, &v)))
               break;
            VlmCheck(&v, s->Crc[out], &s->Sums[(size_t)out * VlmBlockCount(s->Width, s->Height)], &chk);
            VlmCheckText(&chk, s->Width, s->Height, s->Crc[out], txt, sizeof(txt));
            d12v_line(c, "segment=%s vop=%u frame=%u surface=%u %s", run->item, (unsigned)vop.Index, (unsigned)out,
                      (unsigned)surface, txt);
            d12v_vdec_compare(&st, chk.Close, "vop=%u surface=%u %s", (unsigned)vop.Index, (unsigned)surface, txt);
         }
      }
      d12v_vdec_seg_end(&it, &d, &st, NULL);
      free(buf);
   }
   d12v_dec_close(&d);
}

/* ---- VP8 的一段 ----------------------------------------------------------------- */

/* 一段 VP8：每帧交图像参数、片控制与码流；显示帧读回所指的层算 I420 的 MD5。 */
static void
d12v_leg_vp8(D12V_LEG_KMT *k, D12V_CTX *c, const VDV8_SEGMENT *seg)
{
   static VP8H_STATE state; /* 概率表与参考号的状态，每段重来（约 9 KiB，放静态区） */
   D12V_VDEC_ITEM it;
   D12V_VDEC_SEG st;
   D12V_DEC d;
   uint8_t *buf = NULL;
   uint32_t cap = 0;
   uint32_t shown = 0;
   int rc;

   memset(&it, 0, sizeof(it));
   it.c = c;
   memset(&st, 0, sizeof(st));
   st.name = seg->Name;
   memset(&d, 0, sizeof(d));
   d.width = seg->Width;
   d.height = seg->Height;
   d.fmt = DXGI_FORMAT_NV12;
   for (uint32_t i = 0; i < seg->FrameCount; i++)
      if (seg->Off[i + 1u] - seg->Off[i] > cap)
         cap = seg->Off[i + 1u] - seg->Off[i];
   rc = d12v_dec_open(c, &D3D12_VIDEO_DECODE_PROFILE_VP8, DXGI_FORMAT_NV12, seg->Width, seg->Height, VP8H_SURFACES,
                      (uint64_t)cap + 16u, &d);
   if (d12v_vdec_opened(&it, &d, rc, seg->Name)) {
      buf = (uint8_t *)malloc((size_t)d.lay.packed_bytes);
      if (buf == NULL) {
         d12v_line(c, "segment=%s out of memory for the %llu-byte readback", seg->Name,
                   (unsigned long long)d.lay.packed_bytes);
         d12v_fail(c, "segment=%s out of memory for the readback", seg->Name);
      }
      Vp8hStateInit(&state);
      for (uint32_t i = 0; buf != NULL && !it.stop && i < seg->FrameCount; i++) {
         const uint8_t *frame = seg->Data + seg->Off[i];
         const uint32_t len = seg->Off[i + 1u] - seg->Off[i];
         VP8H_FRAME fr;
         char fwhy[200];

         if (Vp8hParse(&state, frame, len, i, &fr, fwhy, sizeof(fwhy)) == 0) {
            d12v_line(c, "segment=%s frame=%u %s", seg->Name, (unsigned)i, fwhy);
            d12v_fail(c, "segment=%s frame=%u %s", seg->Name, (unsigned)i, fwhy);
            break;
         }
         {
            D12V_DEC_FRAME f;

            memset(&f, 0, sizeof(f));
            f.pic = &fr.Pic;
            f.pic_bytes = (UINT)sizeof(fr.Pic);
            f.slices = &fr.Slice;
            f.slice_bytes = (UINT)sizeof(fr.Slice);
            f.stream = frame;
            f.stream_bytes = len;
            f.layer = fr.Current;
            if (FAILED(d12v_dec_frame(&d, &f))) {
               it.stop = 1;
               break;
            }
         }
         st.decoded++;
         if (k != NULL)
            k->jobs++;
         if (fr.ShowFrame != 0u) {
            char hex[VPA_MD5_HEX_BYTES];
            const char *want = (shown < seg->Md5Count) ? seg->Md5[shown] : "(none)";

            if (FAILED(d12v_dec_read(&d, fr.Current, buf)) ||
                d.lay.row_bytes[1] != d.lay.row_bytes[0]) {
               if (d.step == NULL)
                  d12v_dec_step(&d, "chroma_pitch", E_UNEXPECTED);
               it.stop = 1;
               break;
            }
            Vp8hI420Md5(buf, (uint32_t)d.lay.row_bytes[0], (uint32_t)(d.lay.rows[0] * d.lay.row_bytes[0]), seg->Width,
                        seg->Height, hex);
            d12v_line(c, "segment=%s frame=%u layer=%u md5 %s expected %s", seg->Name, (unsigned)i,
                      (unsigned)fr.Current, hex, want);
            d12v_vdec_compare(&st, shown < seg->Md5Count && strcmp(hex, want) == 0,
                              "frame=%u layer=%u md5=%s want=%s", (unsigned)i, (unsigned)fr.Current, hex, want);
            shown++;
         } else {
            d12v_line(c, "segment=%s frame=%u hidden frame submitted to layer %u; output not compared", seg->Name,
                      (unsigned)i, (unsigned)fr.Current);
         }
         Vp8hFinish(&state, &fr);
      }
      d12v_vdec_seg_end(&it, &d, &st, NULL);
      free(buf);
   }
   d12v_dec_close(&d);
}

/* ---- JPEG 的一张图 -------------------------------------------------------------- */

/* 一张图的 PSNR 与灰度图的色度检查。回 1 = 通过；why 写读数。fmt 是 NV12 或 YUY2。 */
static int
d12v_jpg_judge(D12V_CTX *c, const VDVJ_IMAGE *im, const VPJ_PARSE *p, const VPJ_REF *ref, const D12V_DEC *d,
               const uint8_t *buf, DXGI_FORMAT fmt, char *why, size_t cap)
{
   const uint32_t w = p->Width;
   const uint32_t h = p->Height;
   const uint32_t cw = (w + 1u) / 2u;
   const uint32_t ch = (h + 1u) / 2u;
   const size_t yp = (size_t)d->lay.row_bytes[0];
   uint8_t *lum = NULL, *cb = NULL, *cr = NULL;
   double py, pc;
   uint32_t bad = 0;
   int ok = 0;

   if (fmt == DXGI_FORMAT_YUY2) {
      /* YUY2 的亮度在每 4 字节的第 0、2 个字节上，先拆成紧凑的亮度平面再比。 */
      lum = (uint8_t *)malloc((size_t)w * h);
      if (lum == NULL) {
         snprintf(why, cap, "out of memory for the %ux%u luma plane", (unsigned)w, (unsigned)h);
         return 0;
      }
      for (uint32_t y = 0; y < h; y++) {
         const uint8_t *row = buf + (size_t)y * yp;

         for (uint32_t x = 0; x < w; x++)
            lum[(size_t)y * w + x] = row[2u * x];
      }
      py = VpjPsnr(VpjSse(lum, w, ref->Y, w, w, h), (uint64_t)w * (uint64_t)h);
      free(lum);
   } else {
      py = VpjPsnr(VpjSse(buf, yp, ref->Y, w, w, h), (uint64_t)w * (uint64_t)h);
   }
   /* 灰度图：WIC 只给 8bppGray 的亮度参照，色度参照为空，不做色度的 PSNR。NV12 输出的
    * 色度平面应全为 0x80（驱动的色度填充）；YUY2 没有独立的色度平面，只判亮度。 */
   if (ref->Gray != 0) {
      if (fmt != DXGI_FORMAT_YUY2) {
         const uint8_t *uv = buf + (size_t)d->lay.rows[0] * (size_t)d->lay.row_bytes[0];
         const size_t up = (size_t)d->lay.row_bytes[1];

         for (uint32_t y = 0; y < ch; y++)
            for (uint32_t x = 0; x < 2u * cw; x++)
               if (uv[(size_t)y * up + x] != 0x80u)
                  bad++;
      }
      d12v_line(c, "image=%s psnr y %.2f dB against WIC (8bppGray); chroma bytes not 0x80: %u%s", im->Name, py,
                (unsigned)bad, fmt == DXGI_FORMAT_YUY2 ? " (YUY2, chroma not checked)" : "");
      if (py < VPJ_PSNR_MIN || bad != 0u) {
         snprintf(why, cap, "luma psnr %.2f dB (want >= %.0f) and %u chroma byte(s) not 0x80", py, VPJ_PSNR_MIN,
                  (unsigned)bad);
         return 0;
      }
      return 1;
   }
   cb = (uint8_t *)malloc((size_t)cw * ch);
   cr = (uint8_t *)malloc((size_t)cw * ch);
   if (cb == NULL || cr == NULL) {
      snprintf(why, cap, "out of memory for the %ux%u chroma planes", (unsigned)cw, (unsigned)ch);
      free(cb);
      free(cr);
      return 0;
   }
   if (fmt == DXGI_FORMAT_YUY2) {
      /* YUY2：每 4 字节是 Y0 Cb Y1 Cr；色度按每 2 行取平均换到 4:2:0（WIC 把 4:2:2 的原采样
       * 色度换到 4:2:0 时同一算法）。 */
      for (uint32_t y = 0; y < ch; y++) {
         const uint8_t *r0 = buf + (size_t)(2u * y) * yp;
         const uint8_t *r1 = (2u * y + 1u < h) ? r0 + yp : r0;

         for (uint32_t x = 0; x < cw; x++) {
            cb[(size_t)y * cw + x] = (uint8_t)(((unsigned)r0[4u * x + 1u] + (unsigned)r1[4u * x + 1u] + 1u) >> 1);
            cr[(size_t)y * cw + x] = (uint8_t)(((unsigned)r0[4u * x + 3u] + (unsigned)r1[4u * x + 3u] + 1u) >> 1);
         }
      }
   } else {
      const uint8_t *uv = buf + (size_t)d->lay.rows[0] * (size_t)d->lay.row_bytes[0];
      const size_t up = (size_t)d->lay.row_bytes[1];

      for (uint32_t y = 0; y < ch; y++)
         for (uint32_t x = 0; x < cw; x++) {
            cb[(size_t)y * cw + x] = uv[(size_t)y * up + 2u * x];
            cr[(size_t)y * cw + x] = uv[(size_t)y * up + 2u * x + 1u];
         }
   }
   {
      const uint64_t count = 2u * (uint64_t)cw * ch;
      const double avg = VpjPsnr(VpjSse(cb, cw, ref->CbAvg, cw, cw, ch) + VpjSse(cr, cw, ref->CrAvg, cw, cw, ch), count);
      const double dec = VpjPsnr(VpjSse(cb, cw, ref->CbDec, cw, cw, ch) + VpjSse(cr, cw, ref->CrDec, cw, cw, ch), count);

      pc = (avg > dec) ? avg : dec;
   }
   free(cb);
   free(cr);
   d12v_line(c, "image=%s psnr y %.2f dB, chroma %.2f dB (WIC chroma %ux%u averaged to 4:2:0) against WIC planar "
                "Y/Cb/Cr",
             im->Name, py, pc, (unsigned)ref->NativeCw, (unsigned)ref->NativeCh);
   if (py < VPJ_PSNR_MIN || pc < VPJ_PSNR_MIN) {
      snprintf(why, cap, "psnr y %.2f dB, chroma %.2f dB (want both >= %.0f)", py, pc, VPJ_PSNR_MIN);
      return 0;
   }
   ok = 1;
   return ok;
}

/* 一张图画进一项：对 WIC、解一帧、读回、判 PSNR。p 是这张图的解析结果，profile 是
 * d12v_jpg_profiles 的下标，fmt 是 NV12 或 YUY2。 */
static void
d12v_jpg_image(D12V_LEG_KMT *k, D12V_CTX *c, const VDVJ_IMAGE *im, const VPJ_PARSE *p, unsigned profile,
               DXGI_FORMAT fmt)
{
   const D12V_JPG_PROFILE *pf = &d12v_jpg_profiles[profile];
   D12V_VDEC_ITEM it;
   D12V_VDEC_SEG st;
   D12V_DEC d;
   VPJ_REF ref;
   uint8_t *buf = NULL;
   char why[400];
   const UINT w2 = (im->Width + 1u) & ~1u;
   const UINT h2 = (fmt == DXGI_FORMAT_NV12) ? ((im->Height + 1u) & ~1u) : im->Height;
   int rc;

   memset(&it, 0, sizeof(it));
   it.c = c;
   memset(&st, 0, sizeof(st));
   st.name = im->Name;
   memset(&d, 0, sizeof(d));
   d.width = w2;
   d.height = h2;
   d.fmt = fmt;
   memset(&ref, 0, sizeof(ref));
   why[0] = '\0';
   if (p->Sampling == VPJ_SAMP_GRAY)
      d12v_line(c, "image=%s size=%ux%u sampling=%s profile=%s output=%s (one component)", im->Name,
                (unsigned)p->Width, (unsigned)p->Height, VpjSamplingName(p->Sampling), pf->name,
                fmt == DXGI_FORMAT_YUY2 ? "YUY2" : "NV12");
   else
      d12v_line(c, "image=%s size=%ux%u sampling=%s profile=%s output=%s", im->Name, (unsigned)p->Width,
                (unsigned)p->Height, VpjSamplingName(p->Sampling), pf->name,
                fmt == DXGI_FORMAT_YUY2 ? "YUY2" : "NV12");
   if (VpjWicDecode(im->Data, im->Bytes, &ref, why, sizeof(why)) == 0) {
      d12v_line(c, "image=%s %s", im->Name, why);
      d12v_fail(c, "image=%s %s", im->Name, why);
      return;
   }
   if (ref.W != p->Width || ref.H != p->Height) {
      d12v_line(c, "image=%s WIC reports %ux%u but SOF says %ux%u", im->Name, (unsigned)ref.W, (unsigned)ref.H,
                (unsigned)p->Width, (unsigned)p->Height);
      d12v_fail(c, "image=%s the WIC reference differs in size from SOF", im->Name);
      VpjRefFree(&ref);
      return;
   }
   rc = d12v_dec_open(c, pf->profile, fmt, w2, h2, 1u, (uint64_t)im->Bytes + 16u, &d);
   if (d12v_vdec_opened(&it, &d, rc, im->Name)) {
      D12V_JPG_FRAME f;

      memset(&f, 0, sizeof(f));
      f.pic = &p->Pp;
      f.pic_bytes = (UINT)sizeof(p->Pp);
      f.qm = (p->HaveQm != 0) ? &p->Qm : NULL;
      f.qm_bytes = (UINT)sizeof(p->Qm);
      f.huff = (p->HaveHuff != 0) ? &p->Huff : NULL;
      f.huff_bytes = (UINT)sizeof(p->Huff);
      f.stream = im->Data;
      f.stream_bytes = im->Bytes;
      buf = (uint8_t *)malloc((size_t)d.lay.packed_bytes);
      if (buf == NULL) {
         d12v_line(c, "image=%s out of memory for the %llu-byte readback", im->Name,
                   (unsigned long long)d.lay.packed_bytes);
         d12v_fail(c, "image=%s out of memory for the readback", im->Name);
      } else if (SUCCEEDED(d12v_jpg_frame(&d, &f))) {
         st.decoded++;
         if (k != NULL)
            k->jobs++;
         if (SUCCEEDED(d12v_dec_read(&d, 0u, buf))) {
            char txt[300];

            st.compared++;
            if (d12v_jpg_judge(c, im, p, &ref, &d, buf, fmt, txt, sizeof(txt))) {
               st.pass++;
            } else if (st.first[0] == '\0') {
               snprintf(st.first, sizeof(st.first), "image=%s %s", im->Name, txt);
            }
         }
      }
      d12v_vdec_seg_end(&it, &d, &st, NULL);
      free(buf);
   }
   VpjRefFree(&ref);
   d12v_dec_close(&d);
}

/* ---- 两项与组的表 --------------------------------------------------------------- */

/* 名称以 "vleg_" 开头的项：在运行表与 VP8 的段表里找名字。 */
static void
d12v_vleg_item(D12V_CTX *c)
{
   D12V_LEG_KMT *k = d12v_leg_kmt(c, &g_d12v_vleg);
   const char *n = c->test + 5; /* 跳过 "vleg_" */

   for (unsigned i = 0; i < 9u; i++) {
      const D12V_LEG_RUN *run = &d12v_leg_runs[i];

      if (strcmp(n, run->item) != 0)
         continue;
      if (!d12v_leg_start(c, k, run->profile, 1))
         return;
      if (run->mpeg4) {
         const VLM4_VEC_SEGMENT *s = d12v_leg_seg4(run->seg);

         if (s == NULL)
            d12v_fail(c, "segment=%s is missing from the MPEG-4 vector table", run->item);
         else
            d12v_leg_m4(k, c, run, s);
      } else {
         const VLM2_VEC_SEGMENT *s = d12v_leg_seg2(run->seg);

         if (s == NULL)
            d12v_fail(c, "segment=%s is missing from the MPEG-1/2 vector table", run->item);
         else
            d12v_leg_m2(k, c, run, s);
      }
      return;
   }
   for (uint32_t i = 0; i < VDV8_SEGMENT_COUNT; i++) {
      if (strcmp(n, k_vdv8_segments[i].Name) != 0)
         continue;
      if (!d12v_leg_start(c, k, &D3D12_VIDEO_DECODE_PROFILE_VP8, 1))
         return;
      d12v_leg_vp8(k, c, &k_vdv8_segments[i]);
      return;
   }
   d12v_fail(c, "the probe has no run or segment named %s", c->test);
}

/* 六行 profile 是否报告：有 VDPU121 节点时，期望报告除 MPEG-1 外的各行，没有时不报告；无法读取元数据时不判定。
 * 别家显卡上没有这些 profile 时打 SKIP。 */
static void
d12v_vleg_profiles(D12V_CTX *c)
{
   D12V_LEG_KMT *k = d12v_leg_kmt(c, &g_d12v_vleg);
   unsigned reported = 0;
   int bad = 0;

   if (!k->opened) {
      d12v_line(c, "adapter KMT open nt=0x%08lx", (unsigned long)k->open_st);
      d12v_skip(c, "reason=kmt_adapter hr=0x%08lx", (unsigned long)k->open_st);
      return;
   }
   d12v_line(c, "VIDEO_STATE %s version=%u LegNode=%u JpgNode=%u; node metadata %s leg_node=%u jpg_node=%u "
                "type_st=0x%08lx",
             k->before_ok ? "read" : "unreadable", (unsigned)k->before.Version, (unsigned)k->before.LegNode,
             (unsigned)k->before.JpgNode, k->node_readable ? "read" : "unreadable", (unsigned)k->leg_node,
             (unsigned)k->jpg_node, (unsigned long)k->type_st);
   if (!k->before_ok)
      d12v_line(c, "VIDEO_STATE unreadable: %s", k->state_why);
   for (unsigned i = 0; i < 6u; i++) {
      const int r = d12v_vdec_profile_reported(c, d12v_leg_profiles[i].profile);
      const int expect =
         (c->own && k->node_readable) ? d12v_leg_want(d12v_leg_profiles[i].profile, k->leg_node) : -1;

      if (r < 0)
         return;
      reported += (unsigned)r;
      d12v_line(c, "profile=%s reported=%d expect=%s", d12v_leg_profiles[i].name, r,
                expect < 0 ? "none" : (expect ? "1" : "0"));
      if (expect >= 0 && r != expect)
         bad = 1;
   }
   if (!c->own) {
      if (reported == 0u)
         d12v_skip(c, "reason=profile_not_reported profiles=6");
      return;
   }
   if (!k->node_readable) {
      d12v_skip(c, "reason=node_metadata_unreadable");
      return;
   }
   if (bad)
      d12v_own(c, 0, "legacy_profiles reported=%u want=%u (VIDEO_STATE names VDPU121 node %u)", reported,
               k->leg_node != 0u ? 5u : 0u, (unsigned)k->leg_node);
}

static void
d12v_vleg_counters(D12V_CTX *c)
{
   d12v_leg_counters(c, d12v_leg_kmt(c, &g_d12v_vleg), 1);
}

/* 名称以 "vjpg_" 开头的项：十张内置图、经 JPEG_VLD_420 的一张与 YUY2 的一张。 */
static void
d12v_vjpg_item(D12V_CTX *c)
{
   D12V_LEG_KMT *k = d12v_leg_kmt(c, &g_d12v_vjpg);
   const char *n = c->test + 5; /* 跳过 "vjpg_" */
   const VDVJ_IMAGE *im = NULL;
   unsigned profile = 0;
   DXGI_FORMAT fmt = DXGI_FORMAT_NV12;
   const GUID *guid = NULL;
   VPJ_PARSE p;
   char why[300];

   if (strcmp(n, "testorig-jpeg420") == 0) {
      im = &k_vdvj_decode[0];
      profile = 3u;
      guid = d12v_jpg_profiles[profile].profile;
   } else if (strcmp(n, "ticket267-yuy2") == 0) {
      im = &k_vdvj_decode[1];
      profile = 1u;
      fmt = DXGI_FORMAT_YUY2;
      guid = d12v_jpg_profiles[profile].profile;
   } else {
      for (uint32_t i = 0; i < VDVJ_DECODE_COUNT; i++)
         if (strcmp(n, k_vdvj_decode[i].Name) == 0)
            im = &k_vdvj_decode[i];
      if (im == NULL) {
         d12v_fail(c, "the probe has no image named %s", c->test);
         return;
      }
   }
   if (VpjParse(im->Data, im->Bytes, &p, why, sizeof(why)) == 0) {
      d12v_line(c, "image=%s %s", im->Name, why);
      d12v_fail(c, "image=%s %s", im->Name, why);
      return;
   }
   if (guid == NULL) {
      profile = VpjProfileSampling(&p);
      guid = d12v_jpg_profiles[profile].profile;
   }
   if (!d12v_leg_start(c, k, guid, 2))
      return;
   d12v_jpg_image(k, c, im, &p, profile, fmt);
}

/* 六行 JPEG profile 报没报：有 RKJPEGD 节点时期望都报出，没有时不报。 */
static void
d12v_vjpg_profiles(D12V_CTX *c)
{
   D12V_LEG_KMT *k = d12v_leg_kmt(c, &g_d12v_vjpg);
   unsigned reported = 0;
   int bad = 0;

   if (!k->opened) {
      d12v_line(c, "adapter KMT open nt=0x%08lx", (unsigned long)k->open_st);
      d12v_skip(c, "reason=kmt_adapter hr=0x%08lx", (unsigned long)k->open_st);
      return;
   }
   d12v_line(c, "VIDEO_STATE %s version=%u JpgNode=%u; node metadata %s jpg_node=%u type_st=0x%08lx",
             k->before_ok ? "read" : "unreadable", (unsigned)k->before.Version, (unsigned)k->before.JpgNode,
             k->node_readable ? "read" : "unreadable", (unsigned)k->jpg_node, (unsigned long)k->type_st);
   if (!k->before_ok)
      d12v_line(c, "VIDEO_STATE unreadable: %s", k->state_why);
   for (unsigned i = 0; i < 6u; i++) {
      const int r = d12v_vdec_profile_reported(c, d12v_jpg_profiles[i].profile);
      const int expect = (c->own && k->node_readable) ? (k->jpg_node != 0u ? 1 : 0) : -1;

      if (r < 0)
         return;
      reported += (unsigned)r;
      d12v_line(c, "profile=%s reported=%d expect=%s", d12v_jpg_profiles[i].name, r,
                expect < 0 ? "none" : (expect ? "1" : "0"));
      if (c->own && k->node_readable && (r != (k->jpg_node != 0u ? 1 : 0)))
         bad = 1;
   }
   if (!c->own) {
      if (reported == 0u)
         d12v_skip(c, "reason=profile_not_reported profiles=6");
      return;
   }
   if (!k->node_readable) {
      d12v_skip(c, "reason=node_metadata_unreadable");
      return;
   }
   if (bad)
      d12v_own(c, 0, "jpeg_profiles reported=%u want=%u (VIDEO_STATE names RKJPEGD node %u)", reported,
               k->jpg_node != 0u ? 6u : 0u, (unsigned)k->jpg_node);
}

static void
d12v_vjpg_counters(D12V_CTX *c)
{
   d12v_leg_counters(c, d12v_leg_kmt(c, &g_d12v_vjpg), 2);
}

static const D12V_SUBTEST d12v_vleg_tests[] = {
   { "vleg_profiles", d12v_vleg_profiles },
   { "vleg_mpeg2-matrixbench", d12v_vleg_item },
   { "vleg_mpeg2-sony-ct3", d12v_vleg_item },
   { "vleg_mpeg2-field", d12v_vleg_item },
   { "vleg_mpeg2-matrixbench-both", d12v_vleg_item },
   { "vleg_mpeg1-zelda", d12v_vleg_item },
   { "vleg_mpeg1-japad", d12v_vleg_item },
   { "vleg_mpeg1-zelda-both", d12v_vleg_item },
   { "vleg_mpeg4-demo", d12v_vleg_item },
   { "vleg_mpeg4-packed", d12v_vleg_item },
   { "vleg_vp8-own-001", d12v_vleg_item },
   { "vleg_vp8-own-002", d12v_vleg_item },
   { "vleg_vp8-own-003", d12v_vleg_item },
   { "vleg_vp8-own-004", d12v_vleg_item },
   { "vleg_vp8-own-005", d12v_vleg_item },
   { "vleg_vp8-own-006", d12v_vleg_item },
   { "vleg_vp8-own-007", d12v_vleg_item },
   { "vleg_vp8-own-008", d12v_vleg_item },
   { "vleg_vp8-own-009", d12v_vleg_item },
   { "vleg_vp8-own-010", d12v_vleg_item },
   { "vleg_vp8-own-011", d12v_vleg_item },
   { "vleg_vp8-own-012", d12v_vleg_item },
   { "vleg_vp8-own-013", d12v_vleg_item },
   { "vleg_vp8-own-014", d12v_vleg_item },
   { "vleg_vp8-own-015", d12v_vleg_item },
   { "vleg_vp8-own-016", d12v_vleg_item },
   { "vleg_vp8-own-017", d12v_vleg_item },
   { "vleg_vp8-own-018", d12v_vleg_item },
   { "vleg_counters", d12v_vleg_counters },
};

static const D12V_SUBTEST d12v_vjpg_tests[] = {
   { "vjpg_profiles", d12v_vjpg_profiles },
   { "vjpg_jpeg-testorig", d12v_vjpg_item },
   { "vjpg_jpeg-ticket267", d12v_vjpg_item },
   { "vjpg_jpeg-image-small", d12v_vjpg_item },
   { "vjpg_jpeg-mjpeg-field", d12v_vjpg_item },
   { "vjpg_jpeg-landscape5", d12v_vjpg_item },
   { "vjpg_jpeg-20242", d12v_vjpg_item },
   { "vjpg_jpeg-ycbcr444", d12v_vjpg_item },
   { "vjpg_jpeg-ycbcr420-dri4", d12v_vjpg_item },
   { "vjpg_jpeg-gray", d12v_vjpg_item },
   { "vjpg_jpeg-crtab0", d12v_vjpg_item },
   { "vjpg_testorig-jpeg420", d12v_vjpg_item },
   { "vjpg_ticket267-yuy2", d12v_vjpg_item },
   { "vjpg_counters", d12v_vjpg_counters },
};

static const D12V_GROUP d12v_vleg_group = {
   "-vdeclegacy",
   d12v_vleg_tests,
   (unsigned)(sizeof(d12v_vleg_tests) / sizeof(d12v_vleg_tests[0])),
};

static const D12V_GROUP d12v_vjpg_group = {
   "-vdecjpeg",
   d12v_vjpg_tests,
   (unsigned)(sizeof(d12v_vjpg_tests) / sizeof(d12v_vjpg_tests[0])),
};

#endif /* D3D12PROBE_VLEG_H */
