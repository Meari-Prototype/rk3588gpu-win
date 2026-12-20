/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_vaux.h —— -vaux：视频队列、立即写入、时间戳与解码统计查询、查询解析与谓词
 * （模块文档 docs\video\testing\d3d12probe-video\）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：VID-TEST-D12V
 *
 * 本文件是 d3d12probe.c 的一部分，在 d3d12probe_vproc.h 之后被包含，不单独编译。全部离屏：
 * 结果读回比对，不建窗口，不在屏幕上绘制。
 *
 * 本文件建的队列只有视频队列、计算队列与复制队列：设备可能建在核心级（驱动在图形档不满足时
 * 按 1_0_CORE 回答），而核心级设备只有计算与复制队列，直接队列在建队列处被运行时拒绝、请求不
 * 到驱动。同一写法在 11_0 的设备上同样成立。
 *
 * 六项：
 *   vaux_queue        三类视频队列（视频区域支持的）各建一条：空列表 Close 与执行、Signal 后 CPU 等
 *                     （5 秒）、Wait 一个由 CPU 信号的栅栏后再 Signal；打印各队列与计算队列的时间戳频率。
 *                     Wait 入队之后任何一步失败，都先在 CPU 上信号那个栅栏、等队列执行完再释放。
 *   vaux_wbi          三类视频列表各录两次 WriteBufferImmediate（第一次两个值，模式 DEFAULT 与
 *                     MARKER_IN；第二次一个值，模式 MARKER_OUT）写 DEFAULT 缓冲，拷进回读缓冲逐个双字比。
 *   vaux_timestamp    三类列表各在一帧工作（解码 H.264 main 的第 0 帧、处理一帧 64×64 NV12 → BGRA、
 *                     编码一帧 352×288 H.264 IDR）前后 EndQuery(TIMESTAMP)；工作建不成的类别用空列表里
 *                     两个连续的时间戳。后一个不小于前一个（通用）；按视频队列的校准换到 CPU 时间轴后
 *                     落在执行前后两次计算队列校准之间、误差不超过 10 毫秒（本驱动的取值；别家显卡上
 *                     不符时打 INFO driver_specific_value 与 SKIP reason=driver_specific_value）。
 *   vaux_decode_stats H.264 的四段向量逐帧解码，每帧 EndQuery(VIDEO_DECODE_STATISTICS) 并解析；main 与 high
 *                     两段再把第 0 帧的各种坏帧（d3d12probe_vpure.h 的 d12v_bad_desc）各解一次，最后解一次好的
 *                     第 0 帧。好帧 Status 0（通用）；错误在片表或片头上的坏帧 Status 不为 0（本驱动的取值，别家
 *                     显卡上同上）；片数据缺损、缺中间或末尾一片的坏帧只打印。每种坏帧打印交出的字节数、片数与
 *                     输出的 CRC32。本驱动上给了 -expect-h264 off 时打 SKIP reason=profile_not_reported；
 *                     其余情形先查 DECODE_PROFILES 里有没有 H.264，规则同 -vdec（d12v_vdec_start）：没报出
 *                     且没给 -expect-h264 时两种适配器都打 SKIP reason=profile_not_reported，给了 on 而没报出
 *                     时本驱动 FAIL。
 *   vaux_resolve      重做 vaux_timestamp 与 vaux_decode_stats 的工作，在最后一张列表里偏移 0 的解析之后
 *                     把全部查询再解析到另两块回读缓冲的偏移 8 与 72 处，与偏移 0 处的结果逐字节比（通用；
 *                     时间戳与 Status 只打印）。解码统计部分报没报 H.264 的判定同上。
 *   vaux_predication  解码、处理、编码三类列表：SetPredication（上传堆缓冲的值 0 与 1，操作 EQUAL_ZERO）
 *                     包住一帧工作，输出预先填 0xA5。值 0 时工作被跳过、输出仍是 0xA5；值 1 时照常
 *                     （解码的 CRC 与向量相同，处理的块中心与 CPU 参照相符，编码写了码流）（通用）。
 *
 * 写法照参考：
 *   - 解码统计查询每帧在 DecodeFrame 之后 EndQuery，随即在同一张解码列表上 ResolveQueryData 到回读堆的
 *     缓冲（D3D12TranslationLayer 的 VideoDecodeStatistics.cpp 的 VideoDecodeStatistics::EndQuery）。
 *   - 查询解析的目的缓冲取回读堆：回读堆的资源始终处于 COPY_DEST（ResolveQueryData 要求的状态），目的
 *     偏移须是 8 的倍数（API 页 nf-d3d12-id3d12graphicscommandlist-resolvequerydata.md）。
 *   - 立即写入的目的缓冲要处于 COPY_DEST（nf-d3d12-id3d12graphicscommandlist2-writebufferimmediate.md）：
 *     DEFAULT 堆的缓冲从 COMMON 隐式提升，执行完衰减回 COMMON（缓冲在任何队列上都衰减），之后在直接
 *     队列上隐式提升到 COPY_SOURCE 拷出。能力位取 D3D12_OPTIONS3 的 WriteBufferImmediateSupportFlags。
 *   - 谓词缓冲放上传堆："The source buffer can be in any heap type"（direct3d12\predication.md）；上传堆的
 *     资源处于 GENERIC_READ，其中含 PREDICATION（即 INDIRECT_ARGUMENT）。EQUAL_ZERO：缓冲值为 0 时其后的
 *     命令不执行。
 *   - 一帧工作复用各组的公共路径：解码 d3d12probe_vdec.h 的 D12V_DEC 与 d12v_dec_*；处理
 *     d3d12probe_vproc.h 的 d12v_vp_env_open 与 d12v_vp_rig_open（录制在本文件，照 d12v_vp_rig_process）；
 *     编码 d3d12probe_venc.h 的协商与建对象（录制在本文件，照 d12v_venc_frame 的 IDR 一帧，码流从偏移 0 写，
 *     不写参数集、不解析元数据）。预填 0xA5 经复制队列上传（纹理在复制队列上访问后衰减回 COMMON）。
 *
 * 判定（两层见 d3d12probe_video.h 文件头）：建对象或某一步被拒时 d12v_reject（本驱动 FAIL、别家显卡
 * SKIP，写哪一步与 hr）；某一类的视频区域不支持时这一类只打印、不判；三类都不支持时按 video_area 被拒。
 * 一帧工作建不成（例如别家显卡不报这一格式）时这一类打印原因：vaux_timestamp 改用空列表，
 * vaux_predication 跳过这一类；三类都没有工作时 vaux_predication 打 SKIP reason=no_work。
 */
#ifndef D3D12PROBE_VAUX_H
#define D3D12PROBE_VAUX_H

#define D12V_AUX_KINDS 3u
#define D12V_AUX_TS_TOL_US 10000 /* 时间戳与直接队列校准之间允许的误差（10 毫秒） */
#define D12V_AUX_FILL 0xA5u      /* 谓词跳过时输出应保持的预填值 */
#define D12V_AUX_STATS_MAX 16u   /* 一段的解码统计查询个数上限（四帧好帧、七种坏帧与末尾一帧好帧） */
#define D12V_AUX_STAT_BYTES ((UINT64)sizeof(D3D12_QUERY_DATA_VIDEO_DECODE_STATISTICS))

static const D3D12_COMMAND_LIST_TYPE d12v_aux_types[D12V_AUX_KINDS] = {
   D3D12_COMMAND_LIST_TYPE_VIDEO_DECODE,
   D3D12_COMMAND_LIST_TYPE_VIDEO_PROCESS,
   D3D12_COMMAND_LIST_TYPE_VIDEO_ENCODE,
};

/* 这一类的视频区域是否支持 */
static int
d12v_aux_area(const D12V_CTX *c, unsigned k)
{
   return k == 0u ? c->area.VideoDecodeSupport != 0 : k == 1u ? c->area.VideoProcessSupport != 0
                                                             : c->area.VideoEncodeSupport != 0;
}

/* 三类都不支持时按被拒处理。返回 1 = 至少一类支持。 */
static int
d12v_aux_any_area(D12V_CTX *c)
{
   if (c->area.VideoDecodeSupport || c->area.VideoProcessSupport || c->area.VideoEncodeSupport)
      return 1;
   d12v_line(c, "skipped area_decode=0 area_process=0 area_encode=0 area_hr=0x%08lx", (unsigned long)c->area_hr);
   d12v_reject(c, "video_area", c->area_hr);
   return 0;
}

/* ---- 三类视频列表上的同名命令 ---------------------------------------------------- */

static void
d12v_aux_end_query(D12V_QUEUE *q, ID3D12QueryHeap *heap, D3D12_QUERY_TYPE type, UINT index)
{
   if (q->dec != NULL)
      q->dec->lpVtbl->EndQuery(q->dec, heap, type, index);
   else if (q->proc != NULL)
      q->proc->lpVtbl->EndQuery(q->proc, heap, type, index);
   else
      q->enc->lpVtbl->EndQuery(q->enc, heap, type, index);
}

static void
d12v_aux_resolve(D12V_QUEUE *q, ID3D12QueryHeap *heap, D3D12_QUERY_TYPE type, UINT start, UINT n, ID3D12Resource *dst,
                 UINT64 offset)
{
   if (q->dec != NULL)
      q->dec->lpVtbl->ResolveQueryData(q->dec, heap, type, start, n, dst, offset);
   else if (q->proc != NULL)
      q->proc->lpVtbl->ResolveQueryData(q->proc, heap, type, start, n, dst, offset);
   else
      q->enc->lpVtbl->ResolveQueryData(q->enc, heap, type, start, n, dst, offset);
}

static void
d12v_aux_predicate(D12V_QUEUE *q, ID3D12Resource *buf, UINT64 offset)
{
   if (q->dec != NULL)
      q->dec->lpVtbl->SetPredication(q->dec, buf, offset, D3D12_PREDICATION_OP_EQUAL_ZERO);
   else if (q->proc != NULL)
      q->proc->lpVtbl->SetPredication(q->proc, buf, offset, D3D12_PREDICATION_OP_EQUAL_ZERO);
   else
      q->enc->lpVtbl->SetPredication(q->enc, buf, offset, D3D12_PREDICATION_OP_EQUAL_ZERO);
}

static void
d12v_aux_wbi(D12V_QUEUE *q, UINT n, const D3D12_WRITEBUFFERIMMEDIATE_PARAMETER *p,
             const D3D12_WRITEBUFFERIMMEDIATE_MODE *m)
{
   if (q->dec != NULL)
      q->dec->lpVtbl->WriteBufferImmediate(q->dec, n, p, m);
   else if (q->proc != NULL)
      q->proc->lpVtbl->WriteBufferImmediate(q->proc, n, p, m);
   else
      q->enc->lpVtbl->WriteBufferImmediate(q->enc, n, p, m);
}

/* 回读缓冲的前 bytes 字节拷进 out */
static HRESULT
d12v_aux_read(ID3D12Resource *rb, void *out, size_t bytes)
{
   D3D12_RANGE range = { 0, (SIZE_T)bytes };
   void *map = NULL;
   HRESULT hr = rb->lpVtbl->Map(rb, 0, &range, &map);

   if (FAILED(hr))
      return hr;
   memcpy(out, map, bytes);
   range.End = 0;
   rb->lpVtbl->Unmap(rb, 0, &range);
   return S_OK;
}

static void
d12v_aux_release(void *p)
{
   if (p != NULL)
      ((IUnknown *)p)->lpVtbl->Release((IUnknown *)p);
}

/* ---- 一帧工作 ------------------------------------------------------------------- */

/* 编码的配置：352×288 H.264 Main、CQP 26、CAVLC、POC 类型 2，只编第 0 帧（IDR） */
static const D12V_VENC_ITEM d12v_aux_enc_item = {
   "vaux_encode", D3D12_VIDEO_ENCODER_CODEC_H264, D3D12_VIDEO_ENCODER_PROFILE_H264_MAIN, 352u, 288u, 10u,
   VPC_PATTERN_A, 0, 0u, 2u, 4u, 5u, 0u, -1, D12V_EXP_H264E,
};

/* 一类视频列表的一帧工作。has_work 为 0 时只有一条这一类的队列（空列表用）。 */
typedef struct D12V_AUX_WORK {
   D12V_CTX *c;
   unsigned kind;          /* 0 解码、1 处理、2 编码 */
   int has_work;
   char none[240];         /* 没有工作的原因 */
   D12V_QUEUE *q;          /* 录制工作的队列 */
   D12V_QUEUE own;         /* 没有工作时用的队列 */
   D12V_QUEUE copy;        /* 解码：预填输出层用的复制队列 */
   /* 解码 */
   int dec_opened;
   D12V_DEC dec;
   const VDV_SEGMENT *seg;
   D12V_H264_PIC pic;      /* H.264 main 的第 0 帧 */
   uint8_t *data;          /* 第 0 帧的码流（pic.data 指向这里） */
   D12V_DEC_FRAME frame;
   uint32_t want_crc;
   /* 处理 */
   int vp_opened;
   D12V_VP_ENV vpe;
   D12V_VP_CFG vcfg;
   D12V_VP_RIG rig;
   /* 编码 */
   D12V_ENC *enc;
} D12V_AUX_WORK;

/* 记下没有工作的原因 */
#if defined(__clang__) || defined(__GNUC__)
__attribute__((format(__printf__, 2, 3)))
#endif
static void
d12v_aux_none(D12V_AUX_WORK *w, const char *fmt, ...)
{
   va_list ap;

   va_start(ap, fmt);
   vsnprintf(w->none, sizeof(w->none), fmt, ap);
   va_end(ap);
}

/* d12v_h264_walk 的回调：只取第 0 帧，复制后停止 */
static int
d12v_aux_first_visit(void *ctx, const D12V_H264_PIC *p)
{
   D12V_AUX_WORK *w = (D12V_AUX_WORK *)ctx;

   w->data = (uint8_t *)malloc(p->bytes);
   if (w->data == NULL)
      return 0;
   memcpy(w->data, p->data, p->bytes);
   w->pic = *p;
   w->pic.data = w->data;
   return 0;
}

/* H.264 main 段 */
static const VDV_SEGMENT *
d12v_aux_main_segment(void)
{
   for (unsigned i = 0; i < VDV_SEGMENT_COUNT; i++)
      if (strcmp(k_vdv_segments[i].Name, "main") == 0)
         return &k_vdv_segments[i];
   return NULL;
}

/* 一帧的解码参数（指向 w->pic） */
static void
d12v_aux_dec_frame(const D12V_H264_PIC *p, D12V_DEC_FRAME *f)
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
   f->offset = 0;
   f->layer = p->layer;
}

static int
d12v_aux_dec_open(D12V_AUX_WORK *w)
{
   char why[200];
   int rc;

   w->seg = d12v_aux_main_segment();
   if (w->seg == NULL) {
      d12v_aux_none(w, "the H.264 vector header has no segment named main");
      return 0;
   }
   rc = d12v_dec_open(w->c, &D3D12_VIDEO_DECODE_PROFILE_H264, DXGI_FORMAT_NV12, w->seg->Width, w->seg->Height,
                      D12V_DEC_LAYERS_AVC, w->seg->Bytes + 16u, &w->dec);
   w->dec_opened = 1;
   if (rc != D12V_DEC_OK) {
      d12v_aux_none(w, "decoder rc=%d step=%s hr=0x%08lx support=0x%x", rc, w->dec.step != NULL ? w->dec.step : "none",
                    (unsigned long)w->dec.hr, (unsigned)w->dec.support.SupportFlags);
      return 0;
   }
   why[0] = '\0';
   if (!d12v_h264_walk(w->seg->Data, w->seg->Bytes, w->dec.layers, d12v_aux_first_visit, w, why, sizeof(why)) ||
       w->data == NULL) {
      d12v_aux_none(w, "first frame of main not taken: %s", why[0] != '\0' ? why : "out of memory");
      return 0;
   }
   if (!d12v_pure_h264_vector_crc(w->seg, 0u, &w->want_crc)) {
      d12v_aux_none(w, "the vector header has no frame with decode index 0");
      return 0;
   }
   d12v_aux_dec_frame(&w->pic, &w->frame);
   if (FAILED(d12v_queue_open(w->c->dev, D3D12_COMMAND_LIST_TYPE_COPY, &w->copy))) {
      d12v_aux_none(w, "copy queue step=%s hr=0x%08lx", w->copy.step, (unsigned long)w->copy.hr);
      return 0;
   }
   w->q = &w->dec.dq;
   return 1;
}

static int
d12v_aux_vp_open(D12V_AUX_WORK *w)
{
   d12v_pure_vp_cfg(&w->vcfg, "vaux_process", DXGI_FORMAT_NV12, DXGI_FORMAT_B8G8R8A8_UNORM, 64u, 64u, 64u, 64u, VPR_M601,
                    VPR_LIMITED);
   if (!d12v_vp_env_open(w->c, &w->vpe)) {
      /* 队列建不成：d12v_vp_env_open 已按被拒记下；已建的那条队列在这里释放（vp_opened 仍为 0，
       * d12v_aux_work_close 不再管它） */
      d12v_vp_env_close(&w->vpe);
      return 0;
   }
   w->vp_opened = 1;
   if (!d12v_vp_rig_open(&w->vpe, &w->vcfg, 0, &w->rig)) {
      d12v_aux_none(w, "processor step=%s hr=0x%08lx %s", w->rig.step != NULL ? w->rig.step : "?",
                    (unsigned long)w->rig.hr, w->rig.what);
      return 0;
   }
   w->q = &w->vpe.pq;
   return 1;
}

static int
d12v_aux_enc_open(D12V_AUX_WORK *w)
{
   D12V_CTX *c = w->c;
   D3D12_FEATURE_DATA_VIDEO_ENCODER_CODEC cd;
   D12V_ENC *e;
   HRESULT hr;

   memset(&cd, 0, sizeof(cd));
   cd.Codec = D3D12_VIDEO_ENCODER_CODEC_H264;
   hr = c->vdev->lpVtbl->CheckFeatureSupport(c->vdev, D3D12_FEATURE_VIDEO_ENCODER_CODEC, &cd, (UINT)sizeof(cd));
   if (FAILED(hr) || !cd.IsSupported) {
      d12v_aux_none(w, "ENCODER_CODEC H264 hr=0x%08lx supported=%d", (unsigned long)hr, cd.IsSupported ? 1 : 0);
      return 0;
   }
   e = (D12V_ENC *)calloc(1, sizeof(*e));
   if (e == NULL) {
      d12v_aux_none(w, "out of memory for the encoder session");
      return 0;
   }
   w->enc = e;
   e->c = c;
   e->it = &d12v_aux_enc_item;
   e->hevc = 0;
   d12v_venc_describe(e);
   if (!d12v_venc_config(e) || !d12v_venc_support(e)) {
      d12v_aux_none(w, "encoder negotiation failed (see the ENCODER_SUPPORT1 line)");
      return 0;
   }
   if (!d12v_venc_open(e)) {
      d12v_aux_none(w, "encoder step=%s hr=0x%08lx", e->step, (unsigned long)e->hr);
      return 0;
   }
   VpcFillFrame(e->it->pattern, e->it->width, e->it->height, 0u, e->src, e->it->width,
                e->src + (size_t)e->it->width * e->it->height, e->it->width);
   hr = d12v_tex_upload(c->dev, &e->cq, &e->input, 0, e->src);
   if (FAILED(hr)) {
      d12v_aux_none(w, "encoder input upload step=%s hr=0x%08lx", e->cq.step != NULL ? e->cq.step : "?",
                    (unsigned long)hr);
      return 0;
   }
   w->q = &e->qa;
   return 1;
}

/* 建一类的一帧工作。建不成时退到这一类的空队列（has_work 0，none 写原因）；空队列也建不成时按被拒
 * 记下并返回 0。工作建立期间记下的判定（各组的协商函数会记 SKIP 或 FAIL）在退到空队列时撤回：工作
 * 本身由 -vdec、-vproc、-venc 判，本组只需要一帧可录的工作。 */
static int
d12v_aux_work_open(D12V_CTX *c, unsigned k, D12V_AUX_WORK *w)
{
   const int verdict = c->verdict;
   char why[sizeof(c->why)], mism[sizeof(c->mism)];
   HRESULT hr;
   int ok;

   memset(w, 0, sizeof(*w));
   w->c = c;
   w->kind = k;
   memcpy(why, c->why, sizeof(why));
   memcpy(mism, c->mism, sizeof(mism));
   ok = k == 0u ? d12v_aux_dec_open(w) : k == 1u ? d12v_aux_vp_open(w) : d12v_aux_enc_open(w);
   if (ok) {
      w->has_work = 1;
      d12v_line(c, "type=%s work=%s", d12v_list_type_name(d12v_aux_types[k]),
                k == 0u ? "decode H.264 main frame 0 (320x240 IDR)"
                : k == 1u ? "process 64x64 NV12 -> B8G8R8A8 BT.601 limited"
                          : "encode 352x288 H.264 Main IDR (CQP 26)");
      return 1;
   }
   if (k == 1u && !w->vp_opened)
      return 0; /* 处理队列建不成，已按被拒记下 */
   c->verdict = verdict;
   memcpy(c->why, why, sizeof(why));
   memcpy(c->mism, mism, sizeof(mism));
   d12v_line(c, "type=%s work=none reason=\"%s\"", d12v_list_type_name(d12v_aux_types[k]), w->none);
   hr = d12v_queue_open(c->dev, d12v_aux_types[k], &w->own);
   if (FAILED(hr)) {
      d12v_line(c, "type=%s queue step=%s hr=0x%08lx", d12v_list_type_name(d12v_aux_types[k]), w->own.step,
                (unsigned long)hr);
      d12v_reject(c, w->own.step, hr);
      return 0;
   }
   w->q = &w->own;
   return 1;
}

static void
d12v_aux_work_close(D12V_AUX_WORK *w)
{
   d12v_queue_close(&w->own);
   d12v_queue_close(&w->copy);
   if (w->dec_opened)
      d12v_dec_close(&w->dec);
   free(w->data);
   if (w->vp_opened) {
      d12v_vp_rig_close(&w->rig);
      d12v_vp_env_close(&w->vpe);
   }
   if (w->enc != NULL) {
      d12v_venc_close(w->enc);
      free(w->enc);
   }
   w->data = NULL;
   w->enc = NULL;
   w->dec_opened = 0;
   w->vp_opened = 0;
}

/* 录编码一帧（IDR，重建帧写进槽 0）：照 d12v_venc_frame 的屏障与参数，码流从偏移 0 写；不透明元数据
 * 在同一张列表里转回 COMMON */
static void
d12v_aux_enc_record(D12V_ENC *e)
{
   const D12V_VENC_ITEM *it = e->it;
   D3D12_VIDEO_ENCODER_PICTURE_CONTROL_CODEC_DATA_H264 pic;
   D3D12_VIDEO_ENCODER_ENCODEFRAME_INPUT_ARGUMENTS in;
   D3D12_VIDEO_ENCODER_ENCODEFRAME_OUTPUT_ARGUMENTS out;
   D3D12_RESOURCE_BARRIER b[4];
   unsigned n = 0;

   memset(&pic, 0, sizeof(pic));
   pic.FrameType = D3D12_VIDEO_ENCODER_FRAME_TYPE_H264_IDR_FRAME;
   pic.pic_parameter_set_id = it->pps_id;
   pic.idr_pic_id = 0;
   pic.PictureOrderCountNumber = 0;
   pic.FrameDecodingOrderNumber = 0;
   memset(&in, 0, sizeof(in));
   in.SequenceControlDesc.Flags = D3D12_VIDEO_ENCODER_SEQUENCE_CONTROL_FLAG_NONE;
   in.SequenceControlDesc.IntraRefreshConfig.Mode = D3D12_VIDEO_ENCODER_INTRA_REFRESH_MODE_NONE;
   in.SequenceControlDesc.RateControl = e->rc;
   in.SequenceControlDesc.PictureTargetResolution = e->res;
   in.SequenceControlDesc.SelectedLayoutMode = D3D12_VIDEO_ENCODER_FRAME_SUBREGION_LAYOUT_MODE_FULL_FRAME;
   in.SequenceControlDesc.FrameSubregionsLayoutData = e->layout;
   in.SequenceControlDesc.CodecGopSequence = e->gop;
   in.PictureControlDesc.IntraRefreshFrameIndex = 0;
   in.PictureControlDesc.Flags = D3D12_VIDEO_ENCODER_PICTURE_CONTROL_FLAG_USED_AS_REFERENCE_PICTURE;
   in.PictureControlDesc.PictureControlCodecData.DataSize = (UINT)sizeof(pic);
   in.PictureControlDesc.PictureControlCodecData.pH264PicData = &pic;
   in.PictureControlDesc.ReferenceFrames.NumTexture2Ds = 0;
   in.pInputFrame = e->input.res;
   in.InputFrameSubresource = 0;
   in.CurrentFrameBitstreamMetadataSize = 0;
   memset(&out, 0, sizeof(out));
   out.Bitstream.pBuffer = e->bitstream;
   out.Bitstream.FrameStartOffset = 0;
   out.ReconstructedPicture.pReconstructedPicture = d12v_venc_slot_tex(e, 0);
   out.ReconstructedPicture.ReconstructedPictureSubresource = d12v_venc_slot_sub(e, 0);
   out.EncoderOutputMetadata.pBuffer = e->md_opaque;
   out.EncoderOutputMetadata.Offset = 0;

   d12v_venc_barrier(&b[n++], e->input.res, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_COMMON,
                     D3D12_RESOURCE_STATE_VIDEO_ENCODE_READ);
   d12v_venc_barrier(&b[n++], e->md_opaque, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_COMMON,
                     D3D12_RESOURCE_STATE_VIDEO_ENCODE_WRITE);
   n += d12v_venc_slot_barriers(e, 0, D3D12_RESOURCE_STATE_VIDEO_ENCODE_WRITE, &b[n]);
   e->qa.enc->lpVtbl->ResourceBarrier(e->qa.enc, n, b);
   e->qa.enc->lpVtbl->EncodeFrame(e->qa.enc, e->enc, e->heap, &in, &out);
   d12v_venc_reverse(b, n);
   e->qa.enc->lpVtbl->ResourceBarrier(e->qa.enc, n, b);
}

/* 录处理一帧：照 d12v_vp_rig_process（一路输入、不旋转、无滤镜） */
static void
d12v_aux_vp_record(D12V_AUX_WORK *w)
{
   D12V_VP_RIG *r = &w->rig;
   const D12V_VP_CFG *cfg = &w->vcfg;
   D3D12_RESOURCE_BARRIER bar[2];
   D3D12_VIDEO_PROCESS_INPUT_STREAM_ARGUMENTS1 in;
   D3D12_VIDEO_PROCESS_OUTPUT_STREAM_ARGUMENTS out;
   const D3D12_RECT src = { 0, 0, (LONG)cfg->iw, (LONG)cfg->ih };
   const D3D12_RECT dst = { 0, 0, (LONG)cfg->ow, (LONG)cfg->oh };

   memset(bar, 0, sizeof(bar));
   for (unsigned i = 0; i < 2u; i++) {
      bar[i].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
      bar[i].Transition.pResource = i == 0u ? r->out.res : r->in[0].res;
      bar[i].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
      bar[i].Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
      bar[i].Transition.StateAfter = i == 0u ? D3D12_RESOURCE_STATE_VIDEO_PROCESS_WRITE : D3D12_RESOURCE_STATE_VIDEO_PROCESS_READ;
   }
   memset(&in, 0, sizeof(in));
   in.InputStream[0].pTexture2D = r->in[0].res;
   in.InputStream[0].Subresource = 0u;
   in.Transform.SourceRectangle = src;
   in.Transform.DestinationRectangle = dst;
   in.Transform.Orientation = D3D12_VIDEO_PROCESS_ORIENTATION_DEFAULT;
   in.Flags = D3D12_VIDEO_PROCESS_INPUT_STREAM_FLAG_NONE;
   in.AlphaBlending.Alpha = 1.0f;
   in.FieldType = D3D12_VIDEO_FIELD_TYPE_NONE;
   memset(&out, 0, sizeof(out));
   out.OutputStream[0].pTexture2D = r->out.res;
   out.OutputStream[0].Subresource = 0u;
   out.TargetRectangle = dst;
   w->q->proc->lpVtbl->ResourceBarrier(w->q->proc, 2, bar);
   w->q->proc->lpVtbl->ProcessFrames1(w->q->proc, r->vp, &out, 1, &in);
   for (unsigned i = 0; i < 2u; i++) {
      const D3D12_RESOURCE_STATES t = bar[i].Transition.StateBefore;

      bar[i].Transition.StateBefore = bar[i].Transition.StateAfter;
      bar[i].Transition.StateAfter = t;
   }
   w->q->proc->lpVtbl->ResourceBarrier(w->q->proc, 2, bar);
}

/* 录制前的准备（解码：码流拷进码流缓冲）。返回 S_OK 或失败的返回值（*step 写哪一步）。 */
static HRESULT
d12v_aux_work_stage(D12V_AUX_WORK *w, const char **step)
{
   HRESULT hr = S_OK;

   *step = NULL;
   if (w->has_work && w->kind == 0u) {
      hr = d12v_dec_stage(&w->dec, w->frame.stream, w->frame.stream_bytes, 0);
      *step = w->dec.step;
   }
   return hr;
}

/* 录一帧工作（列表已 begin）；没有工作时什么都不录 */
static void
d12v_aux_work_record(D12V_AUX_WORK *w)
{
   if (!w->has_work)
      return;
   if (w->kind == 0u)
      d12v_dec_record(&w->dec, &w->frame);
   else if (w->kind == 1u)
      d12v_aux_vp_record(w);
   else
      d12v_aux_enc_record(w->enc);
}

/* ---- vaux_queue ----------------------------------------------------------------- */

static void
d12v_vaux_queue(D12V_CTX *c)
{
   D12V_QUEUE dq;
   UINT64 freq = 0;
   HRESULT hr;

   if (!d12v_aux_any_area(c))
      return;
   hr = d12v_queue_open(c->dev, D3D12_COMMAND_LIST_TYPE_COMPUTE, &dq);
   if (FAILED(hr)) {
      d12v_reject(c, dq.step, hr);
      d12v_queue_close(&dq);
      return;
   }
   hr = dq.queue->lpVtbl->GetTimestampFrequency(dq.queue, &freq);
   d12v_line(c, "type=%s timestamp_frequency=%llu hr=0x%08lx", d12v_list_type_name(D3D12_COMMAND_LIST_TYPE_COMPUTE),
             (unsigned long long)freq, (unsigned long)hr);
   d12v_queue_close(&dq);
   for (unsigned k = 0; k < D12V_AUX_KINDS; k++) {
      const char *tn = d12v_list_type_name(d12v_aux_types[k]);
      D12V_QUEUE q;
      ID3D12Fence *gate = NULL;
      UINT64 before = 0;
      DWORD wr;

      if (!d12v_aux_area(c, k)) {
         d12v_line(c, "type=%s skipped area=0", tn);
         continue;
      }
      int empty_ok = 0, wait_ok = 0, waiting = 0, signaled = 0;
      HRESULT fh = S_OK;

      hr = d12v_queue_open(c->dev, d12v_aux_types[k], &q);
      /* 空列表：Close、执行、Signal 后 CPU 等（d12v_queue_finish） */
      if (SUCCEEDED(hr) && SUCCEEDED(hr = d12v_queue_begin(&q)) && SUCCEEDED(hr = d12v_queue_finish(&q)))
         empty_ok = 1;
      /* 队列 Wait 一个由 CPU 信号的栅栏，再 Signal 自己的栅栏；CPU 信号之前这一值不应完成 */
      if (empty_ok &&
          d12v_queue_step(&q, "create_gate_fence",
                          c->dev->lpVtbl->CreateFence(c->dev, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&gate)) &&
          d12v_queue_step(&q, "queue_wait", q.queue->lpVtbl->Wait(q.queue, gate, 1))) {
         waiting = 1;
         signaled = d12v_queue_step(&q, "signal_after_wait", q.queue->lpVtbl->Signal(q.queue, q.fence, ++q.value));
         if (signaled &&
             d12v_queue_step(&q, "set_event", q.fence->lpVtbl->SetEventOnCompletion(q.fence, q.value, q.event))) {
            wr = WaitForSingleObject(q.event, 50u);
            before = q.fence->lpVtbl->GetCompletedValue(q.fence);
            if (wr == WAIT_OBJECT_0 || before >= q.value)
               d12v_fail(c, "type=%s step=queue_wait the value after Wait completed before the CPU signal "
                            "(completed=%llu value=%llu)",
                         tn, (unsigned long long)before, (unsigned long long)q.value);
         }
      }
      /* Wait(gate, 1) 已入队：不论其后哪一步失败，都先在 CPU 上信号 gate 放开队列，再等队列的栅栏
       * （上限 D12V_WAIT_MS），之后才释放 gate 与队列。没能信号 gate、或队列的 Signal 没有入队而无法
       * 确认队列已执行完时，把设备记为须重建。 */
      if (waiting) {
         if (!d12v_queue_step(&q, "cpu_signal", gate->lpVtbl->Signal(gate, 1))) {
            d12v_mark_rebuild("cpu_signal");
         } else {
            if (!signaled) {
               signaled = d12v_queue_step(&q, "signal_after_cpu_signal",
                                          q.queue->lpVtbl->Signal(q.queue, q.fence, ++q.value));
               if (!signaled)
                  d12v_mark_rebuild("signal_after_cpu_signal");
            }
            if (signaled && SUCCEEDED(d12v_queue_wait_value(&q, q.value, "wait_after_cpu_signal")) && q.step == NULL)
               wait_ok = 1;
         }
      }
      freq = 0;
      if (q.queue != NULL)
         fh = q.queue->lpVtbl->GetTimestampFrequency(q.queue, &freq);
      d12v_line(c, "type=%s empty_list=%s wait_cpu_fence=%s completed_before_cpu_signal=%llu timestamp_frequency=%llu "
                   "freq_hr=0x%08lx step=%s hr=0x%08lx",
                tn, empty_ok ? "ok" : "failed", wait_ok ? "ok" : "failed", (unsigned long long)before,
                (unsigned long long)freq, (unsigned long)fh, q.step != NULL ? q.step : "none", (unsigned long)q.hr);
      if (q.step != NULL)
         d12v_reject(c, q.step, q.hr);
      else if (FAILED(fh))
         d12v_reject(c, "get_timestamp_frequency", fh);
      d12v_aux_release(gate);
      d12v_queue_close(&q);
      if (g_vrebuild != NULL)
         break; /* 设备须重建：其余类别不再在这台设备上运行 */
   }
}

/* ---- vaux_wbi ------------------------------------------------------------------- */

#define D12V_AUX_WBI_VALUES 3u

static void
d12v_vaux_wbi(D12V_CTX *c)
{
   static const D3D12_COMMAND_LIST_SUPPORT_FLAGS bits[D12V_AUX_KINDS] = {
      D3D12_COMMAND_LIST_SUPPORT_FLAG_VIDEO_DECODE,
      D3D12_COMMAND_LIST_SUPPORT_FLAG_VIDEO_PROCESS,
      D3D12_COMMAND_LIST_SUPPORT_FLAG_VIDEO_ENCODE,
   };
   D3D12_FEATURE_DATA_D3D12_OPTIONS3 o3;
   ID3D12Resource *buf = NULL, *rb = NULL;
   D12V_QUEUE cq;
   uint32_t got[D12V_AUX_KINDS * 4u];
   int wrote[D12V_AUX_KINDS] = { 0, 0, 0 };
   HRESULT hr;

   if (!d12v_aux_any_area(c))
      return;
   memset(&o3, 0, sizeof(o3));
   hr = c->dev->lpVtbl->CheckFeatureSupport(c->dev, D3D12_FEATURE_D3D12_OPTIONS3, &o3, (UINT)sizeof(o3));
   d12v_line(c, "OPTIONS3 hr=0x%08lx WriteBufferImmediateSupportFlags=0x%x", (unsigned long)hr,
             (unsigned)o3.WriteBufferImmediateSupportFlags);
   if (FAILED(hr)) {
      d12v_reject(c, "options3", hr);
      return;
   }
   memset(&cq, 0, sizeof(cq));
   if (!d12v_queue_step(&cq, "default_buffer",
                        d12p_buffer_create(c->dev, D3D12_HEAP_TYPE_DEFAULT, sizeof(got), D3D12_RESOURCE_FLAG_NONE, &buf)) ||
       !d12v_queue_step(&cq, "readback_buffer",
                        d12p_buffer_create(c->dev, D3D12_HEAP_TYPE_READBACK, sizeof(got), D3D12_RESOURCE_FLAG_NONE, &rb))) {
      d12v_reject(c, cq.step, cq.hr);
      goto out;
   }
   for (unsigned k = 0; k < D12V_AUX_KINDS; k++) {
      const char *tn = d12v_list_type_name(d12v_aux_types[k]);
      const D3D12_GPU_VIRTUAL_ADDRESS va = buf->lpVtbl->GetGPUVirtualAddress(buf) + (UINT64)k * 16u;
      D3D12_WRITEBUFFERIMMEDIATE_PARAMETER p[D12V_AUX_WBI_VALUES];
      const D3D12_WRITEBUFFERIMMEDIATE_MODE m[D12V_AUX_WBI_VALUES] = {
         D3D12_WRITEBUFFERIMMEDIATE_MODE_DEFAULT, D3D12_WRITEBUFFERIMMEDIATE_MODE_MARKER_IN,
         D3D12_WRITEBUFFERIMMEDIATE_MODE_MARKER_OUT };
      D12V_QUEUE q;

      if (!d12v_aux_area(c, k)) {
         d12v_line(c, "type=%s skipped area=0", tn);
         continue;
      }
      if (!(o3.WriteBufferImmediateSupportFlags & bits[k])) {
         d12v_line(c, "type=%s step=write_buffer_immediate_support flags=0x%x lacks 0x%x", tn,
                   (unsigned)o3.WriteBufferImmediateSupportFlags, (unsigned)bits[k]);
         d12v_reject(c, "write_buffer_immediate_support", E_NOTIMPL);
         continue;
      }
      for (unsigned i = 0; i < D12V_AUX_WBI_VALUES; i++) {
         p[i].Dest = va + (UINT64)i * 4u;
         p[i].Value = 0xD12A0000u | (k << 8) | i;
      }
      hr = d12v_queue_open(c->dev, d12v_aux_types[k], &q);
      if (SUCCEEDED(hr) && SUCCEEDED(hr = d12v_queue_begin(&q))) {
         d12v_aux_wbi(&q, 2u, &p[0], &m[0]);
         d12v_aux_wbi(&q, 1u, &p[2], &m[2]);
         hr = d12v_queue_finish(&q);
      }
      d12v_line(c, "type=%s writes=2 values=0x%08x/default,0x%08x/marker_in;0x%08x/marker_out offset=%u step=%s hr=0x%08lx",
                tn, p[0].Value, p[1].Value, p[2].Value, k * 16u, q.step != NULL ? q.step : "none", (unsigned long)q.hr);
      if (q.step != NULL)
         d12v_reject(c, q.step, q.hr);
      else
         wrote[k] = 1;
      d12v_queue_close(&q);
      if (g_vrebuild != NULL)
         goto out; /* 设备须重建：不再在这台设备上运行 */
   }
   /* 三段一起拷进回读缓冲，用复制队列：只录拷贝，核心级设备上也建得出来 */
   hr = d12v_queue_open(c->dev, D3D12_COMMAND_LIST_TYPE_COPY, &cq);
   if (SUCCEEDED(hr) && SUCCEEDED(hr = d12v_queue_begin(&cq))) {
      cq.gfx->lpVtbl->CopyBufferRegion(cq.gfx, rb, 0, buf, 0, sizeof(got));
      hr = d12v_queue_finish(&cq);
   }
   if (SUCCEEDED(hr))
      d12v_queue_step(&cq, "readback_map", d12v_aux_read(rb, got, sizeof(got)));
   if (cq.step != NULL) {
      d12v_line(c, "copy step=%s hr=0x%08lx", cq.step, (unsigned long)cq.hr);
      d12v_reject(c, cq.step, cq.hr);
      goto out;
   }
   for (unsigned k = 0; k < D12V_AUX_KINDS; k++) {
      unsigned bad = 0;

      if (!wrote[k])
         continue;
      for (unsigned i = 0; i < D12V_AUX_WBI_VALUES; i++) {
         const uint32_t want = 0xD12A0000u | (k << 8) | i;

         if (got[k * 4u + i] != want && bad++ == 0u)
            d12v_fail(c, "type=%s dword=%u got=0x%08x want=0x%08x", d12v_list_type_name(d12v_aux_types[k]), i,
                      got[k * 4u + i], want);
      }
      d12v_line(c, "type=%s readback=0x%08x,0x%08x,0x%08x mismatches=%u", d12v_list_type_name(d12v_aux_types[k]),
                got[k * 4u], got[k * 4u + 1u], got[k * 4u + 2u], bad);
   }
out:
   d12v_queue_close(&cq);
   d12v_aux_release(rb);
   d12v_aux_release(buf);
}

/* ---- 查询的再解析（vaux_resolve 用） ---------------------------------------------- */

/* 再解析：同一张列表里在偏移 0 的那次解析之后，把查询 0～n−1 再解析到两块回读缓冲的偏移 8 与 72 处，
 * 执行完与偏移 0 处的结果逐字节比。放在同一张列表里而不另录一张只有解析的列表：电脑上的 NVIDIA 显卡
 * 在只录了 ResolveQueryData 的编码列表上，ResolveQueryData 调用本身让进程访问冲突退出（解码与处理列表
 * 不会）。 */
#define D12V_AUX_RR_BASE 72u /* 第二块缓冲的偏移；两块缓冲都按 72 + 查询结果的字节数建 */

typedef struct D12V_AUX_RR {
   ID3D12Resource *rb[2];
} D12V_AUX_RR;

static const UINT64 d12v_aux_rr_offs[2] = { 8u, D12V_AUX_RR_BASE };

static HRESULT
d12v_aux_rr_open(ID3D12Device *dev, size_t bytes, D12V_AUX_RR *rr)
{
   HRESULT hr = S_OK;

   memset(rr, 0, sizeof(*rr));
   for (unsigned i = 0; i < 2u && SUCCEEDED(hr); i++)
      hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, D12V_AUX_RR_BASE + bytes, D3D12_RESOURCE_FLAG_NONE, &rr->rb[i]);
   return hr;
}

static void
d12v_aux_rr_close(D12V_AUX_RR *rr)
{
   d12v_aux_release(rr->rb[0]);
   d12v_aux_release(rr->rb[1]);
   rr->rb[0] = rr->rb[1] = NULL;
}

/* 在列表里录两次再解析 */
static void
d12v_aux_rr_record(D12V_QUEUE *q, const D12V_AUX_RR *rr, ID3D12QueryHeap *heap, D3D12_QUERY_TYPE type, UINT n)
{
   for (unsigned i = 0; i < 2u; i++)
      d12v_aux_resolve(q, heap, type, 0, n, rr->rb[i], d12v_aux_rr_offs[i]);
}

/* 执行完：两块缓冲各自偏移处的 bytes 字节与 base（偏移 0 处的结果）逐字节比。what 是明细行的标签。 */
static void
d12v_aux_rr_compare(D12V_CTX *c, const D12V_AUX_RR *rr, UINT n, const uint8_t *base, size_t bytes, const char *what)
{
   uint8_t *got = (uint8_t *)malloc(D12V_AUX_RR_BASE + bytes);

   if (got == NULL) {
      d12v_fail(c, "step=host_memory (%zu bytes)", D12V_AUX_RR_BASE + bytes);
      return;
   }
   for (unsigned i = 0; i < 2u; i++) {
      const UINT64 off = d12v_aux_rr_offs[i];
      size_t first = bytes;
      const HRESULT hr = d12v_aux_read(rr->rb[i], got, (size_t)(D12V_AUX_RR_BASE + bytes));

      if (FAILED(hr)) {
         d12v_reject(c, "resolve_map", hr);
         break;
      }
      for (size_t b = 0; b < bytes; b++)
         if (got[off + b] != base[b]) {
            first = b;
            break;
         }
      d12v_line(c, "%s queries=%u bytes=%zu offset=%llu %s", what, n, bytes, (unsigned long long)off,
                first == bytes ? "identical_to_offset_0" : "differs");
      if (first != bytes)
         d12v_fail(c, "%s offset=%llu byte %zu got 0x%02x want 0x%02x (offset 0)", what, (unsigned long long)off, first,
                   got[off + first], base[first]);
   }
   free(got);
}

/* ---- vaux_timestamp（与 vaux_resolve） -------------------------------------------- */

/* 一类：两次时间戳包住一帧工作（或空列表）。rq 是取时钟校准的参考队列，两次校准都
 * 在它上面录。resolve 为 1 时只做再解析的比对（时间戳本身只打印）。 */
static void
d12v_aux_ts_kind(D12V_CTX *c, D12V_AUX_WORK *w, D12V_QUEUE *rq, int resolve)
{
   const char *tn = d12v_list_type_name(d12v_aux_types[w->kind]);
   D3D12_QUERY_HEAP_DESC hd;
   ID3D12QueryHeap *heap = NULL;
   ID3D12Resource *rb = NULL;
   UINT64 ts[2] = { 0, 0 }, vf = 0, rf = 0, us = 0;
   UINT64 r0g = 0, r0c = 0, vg = 0, vc = 0, r1g = 0, r1c = 0;
   LARGE_INTEGER qpf;
   D12V_AUX_RR rr;
   const char *step = NULL;
   HRESULT hr;

   memset(&rr, 0, sizeof(rr));
   memset(&hd, 0, sizeof(hd));
   hd.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
   hd.Count = 2;
   hd.NodeMask = 0;
   hr = c->dev->lpVtbl->CreateQueryHeap(c->dev, &hd, &IID_ID3D12QueryHeap, (void **)&heap);
   if (FAILED(hr)) {
      step = "create_timestamp_heap";
      goto out;
   }
   hr = d12p_buffer_create(c->dev, D3D12_HEAP_TYPE_READBACK, sizeof(ts), D3D12_RESOURCE_FLAG_NONE, &rb);
   if (FAILED(hr)) {
      step = "readback_buffer";
      goto out;
   }
   if (resolve && FAILED(hr = d12v_aux_rr_open(c->dev, sizeof(ts), &rr))) {
      step = "resolve_buffer";
      goto out;
   }
   hr = d12v_aux_work_stage(w, &step);
   if (FAILED(hr)) {
      step = step != NULL ? step : "stage";
      goto out;
   }
   if (FAILED(hr = w->q->queue->lpVtbl->GetTimestampFrequency(w->q->queue, &vf))) {
      step = "get_timestamp_frequency";
      goto out;
   }
   if (FAILED(hr = rq->queue->lpVtbl->GetTimestampFrequency(rq->queue, &rf)) ||
       FAILED(hr = rq->queue->lpVtbl->GetClockCalibration(rq->queue, &r0g, &r0c))) {
      step = "reference_clock_calibration";
      goto out;
   }
   if (FAILED(hr = w->q->queue->lpVtbl->GetClockCalibration(w->q->queue, &vg, &vc))) {
      step = "get_clock_calibration";
      goto out;
   }
   hr = d12v_queue_begin(w->q);
   if (SUCCEEDED(hr)) {
      d12v_aux_end_query(w->q, heap, D3D12_QUERY_TYPE_TIMESTAMP, 0);
      d12v_aux_work_record(w);
      d12v_aux_end_query(w->q, heap, D3D12_QUERY_TYPE_TIMESTAMP, 1);
      d12v_aux_resolve(w->q, heap, D3D12_QUERY_TYPE_TIMESTAMP, 0, 2, rb, 0);
      if (resolve)
         d12v_aux_rr_record(w->q, &rr, heap, D3D12_QUERY_TYPE_TIMESTAMP, 2);
      hr = d12v_queue_finish(w->q);
   }
   if (FAILED(hr)) {
      step = w->q->step != NULL ? w->q->step : "execute";
      goto out;
   }
   if (FAILED(hr = rq->queue->lpVtbl->GetClockCalibration(rq->queue, &r1g, &r1c))) {
      step = "reference_clock_calibration";
      goto out;
   }
   if (FAILED(hr = d12v_aux_read(rb, ts, sizeof(ts)))) {
      step = "readback_map";
      goto out;
   }
   QueryPerformanceFrequency(&qpf);
   {
      const int ordered = d12v_pure_ts_us(vf, ts[0], ts[1], &us);
      const UINT64 cf = (UINT64)qpf.QuadPart;
      const INT64 a0 = d12v_pure_ts_cpu_us(ts[0], vg, vf, vc, cf), a1 = d12v_pure_ts_cpu_us(ts[1], vg, vf, vc, cf);
      const INT64 lo = (INT64)d12v_pure_ticks_us(r0c, cf), hi = (INT64)d12v_pure_ticks_us(r1c, cf);
      const int in = d12v_pure_ts_in_window(a0, lo, hi, D12V_AUX_TS_TOL_US) &&
                     d12v_pure_ts_in_window(a1, lo, hi, D12V_AUX_TS_TOL_US);

      d12v_line(c, "type=%s work=%s freq=%llu ts=%llu,%llu elapsed_us=%llu calib_gpu=%llu calib_cpu=%llu refq_freq=%llu "
                   "qpc_freq=%llu cpu_us=%lld,%lld refq_window_us=%lld..%lld tolerance_us=%d %s",
                tn, w->has_work ? "frame" : "none", (unsigned long long)vf, (unsigned long long)ts[0],
                (unsigned long long)ts[1], (unsigned long long)us, (unsigned long long)vg, (unsigned long long)vc,
                (unsigned long long)rf, (unsigned long long)cf, (long long)a0, (long long)a1, (long long)lo, (long long)hi,
                D12V_AUX_TS_TOL_US, in ? "in_window" : "out_of_window");
      if (!resolve) {
         if (!ordered)
            d12v_fail(c, "type=%s step=timestamp_order ts=%llu,%llu freq=%llu", tn, (unsigned long long)ts[0],
                      (unsigned long long)ts[1], (unsigned long long)vf);
         /* 时间戳窗是本驱动的取值：别家显卡上不符时写进 INFO，该项打 SKIP reason=driver_specific_value */
         d12v_own(c, in, "type=%s cpu_us=%lld,%lld outside %lld..%lld +-%d", tn, (long long)a0, (long long)a1,
                  (long long)lo, (long long)hi, D12V_AUX_TS_TOL_US);
      } else {
         d12v_aux_rr_compare(c, &rr, 2, (const uint8_t *)ts, sizeof(ts), "timestamp");
      }
   }
out:
   if (step != NULL) {
      d12v_line(c, "type=%s step=%s hr=0x%08lx", tn, step, (unsigned long)hr);
      d12v_reject(c, step, hr);
   }
   d12v_aux_rr_close(&rr);
   d12v_aux_release(rb);
   d12v_aux_release(heap);
}

static void
d12v_aux_timestamps(D12V_CTX *c, int resolve)
{
   D12V_QUEUE rq;
   D12V_AUX_WORK *w;
   HRESULT hr;

   if (!d12v_aux_any_area(c))
      return;
   w = (D12V_AUX_WORK *)malloc(sizeof(*w));
   if (w == NULL) {
      d12v_fail(c, "step=host_memory (%zu bytes)", sizeof(*w));
      return;
   }
   /* 参考队列用计算队列：核心级设备只有计算与复制队列，直接队列在建队列处被运行时
    * 拒绝；时间戳查询在计算列表上照常可用（复制队列只收 COPY_QUEUE_TIMESTAMP）。 */
   hr = d12v_queue_open(c->dev, D3D12_COMMAND_LIST_TYPE_COMPUTE, &rq);
   if (FAILED(hr)) {
      d12v_reject(c, rq.step, hr);
      d12v_queue_close(&rq);
      free(w);
      return;
   }
   for (unsigned k = 0; k < D12V_AUX_KINDS; k++) {
      if (!d12v_aux_area(c, k)) {
         d12v_line(c, "type=%s skipped area=0", d12v_list_type_name(d12v_aux_types[k]));
         continue;
      }
      if (d12v_aux_work_open(c, k, w))
         d12v_aux_ts_kind(c, w, &rq, resolve);
      d12v_aux_work_close(w);
      if (g_vrebuild != NULL)
         break; /* 设备须重建：其余类别不再在这台设备上运行 */
   }
   d12v_queue_close(&rq);
   free(w);
}

static void
d12v_vaux_timestamp(D12V_CTX *c)
{
   d12v_aux_timestamps(c, 0);
}

/* ---- vaux_decode_stats（与 vaux_resolve） ----------------------------------------- */

typedef struct D12V_AUX_STATS {
   D12V_CTX *c;
   D12V_DEC *d;
   ID3D12QueryHeap *heap;
   ID3D12Resource *rb;
   UINT n;                 /* 已提交的查询数 */
   D12V_H264_PIC first;    /* 第 0 帧（改坏后再解一次） */
   uint8_t *first_data;
   int failed;             /* 解码某一步失败 */
   const D12V_AUX_RR *rr;  /* 非空时：这一帧的列表末尾把查询 0～n 再解析一次（vaux_resolve） */
} D12V_AUX_STATS;

/* 解一帧并在其后 EndQuery、解析到回读缓冲的第 n 个位置 */
static int
d12v_aux_stats_decode(D12V_AUX_STATS *s, const D12V_H264_PIC *p)
{
   D12V_DEC_FRAME f;

   if (s->n >= D12V_AUX_STATS_MAX) {
      d12v_dec_step(s->d, "stats_capacity", E_INVALIDARG);
      s->failed = 1;
      return 0;
   }
   d12v_aux_dec_frame(p, &f);
   if (FAILED(d12v_dec_stage(s->d, f.stream, f.stream_bytes, 0)) || FAILED(d12v_dec_begin(s->d))) {
      s->failed = 1;
      return 0;
   }
   d12v_dec_record(s->d, &f);
   d12v_aux_end_query(&s->d->dq, s->heap, D3D12_QUERY_TYPE_VIDEO_DECODE_STATISTICS, s->n);
   d12v_aux_resolve(&s->d->dq, s->heap, D3D12_QUERY_TYPE_VIDEO_DECODE_STATISTICS, s->n, 1, s->rb,
                    (UINT64)s->n * D12V_AUX_STAT_BYTES);
   if (s->rr != NULL)
      d12v_aux_rr_record(&s->d->dq, s->rr, s->heap, D3D12_QUERY_TYPE_VIDEO_DECODE_STATISTICS, s->n + 1u);
   if (FAILED(d12v_dec_end(s->d))) {
      s->failed = 1;
      return 0;
   }
   s->n++;
   return 1;
}

static int
d12v_aux_stats_visit(void *ctx, const D12V_H264_PIC *p)
{
   D12V_AUX_STATS *s = (D12V_AUX_STATS *)ctx;

   if (p->index == 0u) {
      s->first_data = (uint8_t *)malloc(p->bytes);
      if (s->first_data == NULL) {
         d12v_dec_step(s->d, "host_memory", E_OUTOFMEMORY);
         s->failed = 1;
         return 0;
      }
      memcpy(s->first_data, p->data, p->bytes);
      s->first = *p;
      s->first.data = s->first_data;
   }
   return d12v_aux_stats_decode(s, p);
}

/* 一段的解码统计：各帧照常解码并查询，再把第 0 帧的各种坏帧（d12v_pure_h264_bad）各解一次，最后把好的
 * 第 0 帧再解一次。好帧的 Status 要为 0（通用）；坏帧里 must 的几种要不为 0（本驱动的取值），其余只打印。
 * resolve 为 1 时只做 vaux_resolve 的再解析与比对，不判 Status。 */
static void
d12v_aux_stats_segment(D12V_CTX *c, const VDV_SEGMENT *seg, int resolve)
{
   D3D12_QUERY_DATA_VIDEO_DECODE_STATISTICS st[D12V_AUX_STATS_MAX];
   unsigned kinds[D12V_AUX_STATS_MAX]; /* 每个查询的坏帧种类；好帧为 D12V_BAD_N */
   D3D12_QUERY_HEAP_DESC hd;
   D12V_H264_PIC *bad = NULL;
   uint8_t *bad_data = NULL, *zeros = NULL, *crc_buf = NULL;
   D12V_AUX_STATS s;
   D12V_DEC d;
   char why[200] = "";
   unsigned list_n = 0;
   const unsigned *list = d12v_pure_bad_list(seg->Name, &list_n);
   UINT good = 0;
   D12V_AUX_RR rr;
   int rc;

   memset(&s, 0, sizeof(s));
   memset(&rr, 0, sizeof(rr));
   for (UINT i = 0; i < D12V_AUX_STATS_MAX; i++)
      kinds[i] = D12V_BAD_N;
   /* 码流缓冲比整段多留 16 字节：first_mb 一种比源帧长 2 字节 */
   rc = d12v_dec_open(c, &D3D12_VIDEO_DECODE_PROFILE_H264, DXGI_FORMAT_NV12, seg->Width, seg->Height, D12V_DEC_LAYERS_AVC,
                      seg->Bytes + 16u, &d);
   if (rc != D12V_DEC_OK) {
      d12v_line(c, "segment=%s decoder rc=%d step=%s hr=0x%08lx support=0x%x config=0x%x", seg->Name, rc,
                d.step != NULL ? d.step : "decode_support", (unsigned long)d.hr, (unsigned)d.support.SupportFlags,
                (unsigned)d.support.ConfigurationFlags);
      d12v_reject(c, rc == D12V_DEC_FAILED ? d.step : "decode_support", rc == D12V_DEC_FAILED ? d.hr : S_OK);
      d12v_dec_close(&d);
      return;
   }
   s.c = c;
   s.d = &d;
   memset(&hd, 0, sizeof(hd));
   hd.Type = D3D12_QUERY_HEAP_TYPE_VIDEO_DECODE_STATISTICS;
   hd.Count = D12V_AUX_STATS_MAX;
   hd.NodeMask = 0;
   if (!d12v_dec_step(&d, "create_statistics_heap",
                      c->dev->lpVtbl->CreateQueryHeap(c->dev, &hd, &IID_ID3D12QueryHeap, (void **)&s.heap)) ||
       !d12v_dec_step(&d, "readback_buffer",
                      d12p_buffer_create(c->dev, D3D12_HEAP_TYPE_READBACK, D12V_AUX_STATS_MAX * D12V_AUX_STAT_BYTES,
                                         D3D12_RESOURCE_FLAG_NONE, &s.rb)))
      goto stop;
   why[0] = '\0';
   if (!d12v_h264_walk(seg->Data, seg->Bytes, d.layers, d12v_aux_stats_visit, &s, why, sizeof(why)) || s.failed)
      goto stop;
   good = s.n;
   if (s.first_data == NULL || s.first.slice_count == 0u) {
      d12v_fail(c, "frame 0 of %s was not taken (%s)", seg->Name, why);
      goto stop;
   }
   if (list_n != 0u) {
      const UINT cap = (UINT)d.stream_cap;

      bad = (D12V_H264_PIC *)malloc(sizeof(*bad));
      bad_data = (uint8_t *)malloc(cap);
      zeros = (uint8_t *)calloc(cap, 1u);
      crc_buf = (uint8_t *)malloc((size_t)d.lay.packed_bytes);
      if (bad == NULL || bad_data == NULL || zeros == NULL || crc_buf == NULL) {
         d12v_dec_step(&d, "host_memory", E_OUTOFMEMORY);
         goto stop;
      }
      if (resolve) {
         if (!d12v_dec_step(&d, "resolve_buffer",
                            d12v_aux_rr_open(c->dev, (size_t)((good + list_n + 1u) * D12V_AUX_STAT_BYTES), &rr)))
            goto stop;
         s.rr = &rr;
      }
      for (unsigned k = 0; k <= list_n; k++) {
         const unsigned kind = k < list_n ? list[k] : D12V_BAD_N;
         const UINT q = s.n;
         uint32_t crc = 0;
         char note[160] = "";

         *bad = s.first;
         if (kind != D12V_BAD_N) {
            UINT count = 0, bytes = 0;

            if (!d12v_pure_h264_bad(kind, s.first_data, s.first.bytes, s.first.slices, s.first.slice_count, bad_data, cap,
                                    &bytes, bad->slices, &count, note, sizeof(note))) {
               d12v_fail(c, "segment=%s frame=%s was not built: %s", seg->Name, d12v_bad_desc[kind].name, note);
               goto stop;
            }
            bad->data = bad_data;
            bad->bytes = bytes;
            bad->slice_count = count;
         }
         /* 码流缓冲是各帧共用的：本帧之后的字节还留着更早的数据，先整段写 0，坏帧的读数才只取决于交出的字节 */
         if (bad->bytes < cap && FAILED(d12v_dec_stage(&d, zeros, cap - bad->bytes, bad->bytes)))
            goto stop;
         if (!d12v_aux_stats_decode(&s, bad))
            goto stop;
         kinds[q] = kind;
         if (FAILED(d12v_dec_crc(&d, bad->layer, crc_buf, seg->Width, seg->Height, 1u, &crc)))
            goto stop;
         d12v_line(c, "segment=%s query=%u frame=%s slices=%u stream_bytes=%u crc=0x%08X %s", seg->Name, q,
                   kind != D12V_BAD_N ? d12v_bad_desc[kind].name : "good_after", bad->slice_count, bad->bytes, crc, note);
      }
   }
   if (!d12v_dec_step(&d, "readback_map", d12v_aux_read(s.rb, st, (size_t)(s.n * D12V_AUX_STAT_BYTES))))
      goto stop;
   for (UINT i = 0; i < s.n; i++) {
      const unsigned kind = kinds[i];
      const char *name = kind != D12V_BAD_N ? d12v_bad_desc[kind].name : (i < good ? "good" : "good_after");

      d12v_line(c, "segment=%s query=%u frame=%s Status=%d NumMacroblocksAffected=%llu FrameRate=%u/%u BitRate=%u%s",
                seg->Name, i, name, (int)st[i].Status, (unsigned long long)st[i].NumMacroblocksAffected,
                st[i].FrameRate.Numerator, st[i].FrameRate.Denominator, st[i].BitRate,
                kind != D12V_BAD_N && !d12v_bad_desc[kind].must ? " (print only)" : "");
      if (resolve)
         continue;
      if (kind == D12V_BAD_N && st[i].Status != D3D12_VIDEO_DECODE_STATUS_OK)
         d12v_fail(c, "segment=%s query=%u %s frame Status=%d NumMacroblocksAffected=%llu", seg->Name, i, name,
                   (int)st[i].Status, (unsigned long long)st[i].NumMacroblocksAffected);
      /* 坏帧的 Status 是本驱动的取值：别家显卡上不符时写进 INFO，该项打 SKIP reason=driver_specific_value */
      if (kind != D12V_BAD_N && d12v_bad_desc[kind].must)
         d12v_own(c, st[i].Status != D3D12_VIDEO_DECODE_STATUS_OK,
                  "segment=%s query=%u %s frame Status=0 NumMacroblocksAffected=%llu want Status!=0", seg->Name, i, name,
                  (unsigned long long)st[i].NumMacroblocksAffected);
   }
   if (resolve && s.rr != NULL)
      d12v_aux_rr_compare(c, &rr, s.n, (const uint8_t *)st, (size_t)(s.n * D12V_AUX_STAT_BYTES), "decode_statistics");
stop:
   if (d.step != NULL) {
      d12v_line(c, "segment=%s step=%s hr=0x%08lx queries=%u", seg->Name, d.step, (unsigned long)d.hr, s.n);
      d12v_reject(c, d.step, d.hr);
   } else if (s.failed || why[0] != '\0') {
      /* 码流中途解析失败也不得静默通过：已解的帧数不论多少，都判 FAIL */
      d12v_fail(c, "segment=%s walk stopped: %s", seg->Name, why[0] != '\0' ? why : "decode failed");
   }
   free(bad);
   free(bad_data);
   free(zeros);
   free(crc_buf);
   free(s.first_data);
   d12v_aux_rr_close(&rr);
   d12v_aux_release(s.rb);
   d12v_aux_release(s.heap);
   d12v_dec_close(&d);
}

/* resolve 为 0：H.264 的四段向量各做一次（好帧的 Status 为 0 因此在单片、多片、CAVLC、CABAC 与 B 帧上都核对）；
 * 为 1：只做 main 一段。 */
static void
d12v_aux_decode_stats(D12V_CTX *c, int resolve)
{
   if (!c->area.VideoDecodeSupport) {
      d12v_line(c, "skipped area_decode=0 area_hr=0x%08lx", (unsigned long)c->area_hr);
      d12v_reject(c, "decode_area", c->area_hr);
      return;
   }
   /* 本驱动上给了 -expect-h264 off：H.264 解码不报出，无从统计，与 -vdec 同口径打 SKIP */
   if (c->own && g_vexpect[D12V_EXP_H264] == 0) {
      d12v_line(c, "decode_statistics skipped -expect-h264 off");
      d12v_skip(c, "reason=profile_not_reported profile=%s", d12v_pure_profile_name(&D3D12_VIDEO_DECODE_PROFILE_H264));
      return;
   }
   /* 报没报 H.264 与 -vdec 同一规则（d12v_vdec_start）：没报出且没给 -expect-h264 时两种适配器都打
    * SKIP reason=profile_not_reported，给了 on 而没报出时本驱动 FAIL。不先查 profile 时，没报出的 profile
    * 走到 DECODE_SUPPORT 不支持，d12v_reject 在本驱动的适配器上判 FAIL、别家显卡上判 SKIP，同一读数两样结论。 */
   if (!d12v_vdec_start(c, &D3D12_VIDEO_DECODE_PROFILE_H264, D12V_EXP_H264))
      return;
   if (d12v_aux_main_segment() == NULL) {
      d12v_fail(c, "the H.264 vector header has no segment named main");
      return;
   }
   for (unsigned i = 0; i < VDV_SEGMENT_COUNT; i++) {
      if (resolve && &k_vdv_segments[i] != d12v_aux_main_segment())
         continue;
      d12v_aux_stats_segment(c, &k_vdv_segments[i], resolve);
      if (g_vrebuild != NULL)
         return; /* 设备须重建：其余段不再在这台设备上运行 */
   }
}

static void
d12v_vaux_decode_stats(D12V_CTX *c)
{
   d12v_aux_decode_stats(c, 0);
}

static void
d12v_vaux_resolve(D12V_CTX *c)
{
   d12v_aux_timestamps(c, 1);
   if (g_vrebuild != NULL)
      d12v_line(c, "decode_statistics skipped: the device must be recreated after a fence wait timeout");
   else if (c->area.VideoDecodeSupport)
      d12v_aux_decode_stats(c, 1);
   else
      d12v_line(c, "decode_statistics skipped area_decode=0");
}

/* ---- vaux_predication ----------------------------------------------------------- */

/* 输出预填 0xA5 */
static HRESULT
d12v_aux_prefill(D12V_AUX_WORK *w, const char **step)
{
   HRESULT hr = S_OK;
   uint8_t *buf;

   *step = NULL;
   if (w->kind == 2u) {
      /* 码流在 DEFAULT 堆上（见 d3d12probe_venc.h 的码流缓冲说明），预填经
       * UPLOAD 暂存整段拷入，CPU 上等完 */
      uint8_t *up = NULL;

      hr = w->enc->bs_up->lpVtbl->Map(w->enc->bs_up, 0, NULL, (void **)&up);
      if (FAILED(hr)) {
         *step = "prefill_map";
         return hr;
      }
      memset(up, D12V_AUX_FILL, (size_t)w->enc->bs_cap);
      w->enc->bs_up->lpVtbl->Unmap(w->enc->bs_up, 0, NULL);
      hr = d12v_venc_bitstream_write(w->enc, w->enc->bs_cap);
      if (FAILED(hr))
         *step = w->enc->cq.step != NULL ? w->enc->cq.step : "prefill_copy";
      return hr;
   }
   if (w->kind == 0u) {
      buf = (uint8_t *)malloc((size_t)w->dec.lay.packed_bytes);
      if (buf == NULL)
         return E_OUTOFMEMORY;
      memset(buf, D12V_AUX_FILL, (size_t)w->dec.lay.packed_bytes);
      hr = d12v_tex_upload(w->c->dev, &w->copy, &w->dec.tex, w->frame.layer, buf);
      *step = w->copy.step;
   } else {
      const size_t bytes = d12v_pure_vp_bytes(w->vcfg.out_fmt, w->vcfg.ow, w->vcfg.oh);

      buf = (uint8_t *)malloc(bytes);
      if (buf == NULL)
         return E_OUTOFMEMORY;
      memset(buf, D12V_AUX_FILL, bytes);
      hr = d12v_tex_upload(w->c->dev, &w->vpe.cq, &w->rig.out, 0, buf);
      *step = w->vpe.cq.step;
   }
   free(buf);
   return hr;
}

/* 读回输出：*fill_bytes 写不是 0xA5 的字节数，*normal 写"照常"的判定（解码 CRC 与向量相同、处理块中心
 * 都与参照相符、编码码流已写），desc 写读数 */
static HRESULT
d12v_aux_outcome(D12V_AUX_WORK *w, size_t *changed, int *normal, char *desc, size_t cap)
{
   uint8_t *buf = NULL;
   size_t bytes;
   HRESULT hr = S_OK;

   *changed = 0;
   *normal = 0;
   if (w->kind == 2u) {
      /* 码流在 DEFAULT 堆上：先整段拷进常驻映射的回读暂存再读（失败由调用方按
       * 读回失败处理） */
      hr = d12v_venc_bitstream_read(w->enc);
      if (FAILED(hr))
         return hr;
      bytes = (size_t)w->enc->bs_cap;
      for (size_t i = 0; i < bytes; i++)
         *changed += w->enc->bs_map[i] != D12V_AUX_FILL;
      *normal = *changed != 0u;
      snprintf(desc, cap, "bitstream_first_bytes=%02x%02x%02x%02x%02x%02x", w->enc->bs_map[0], w->enc->bs_map[1],
               w->enc->bs_map[2], w->enc->bs_map[3], w->enc->bs_map[4], w->enc->bs_map[5]);
      return S_OK;
   }
   if (w->kind == 0u) {
      uint32_t crc = 0;

      bytes = (size_t)w->dec.lay.packed_bytes;
      buf = (uint8_t *)malloc(bytes);
      if (buf == NULL)
         return E_OUTOFMEMORY;
      hr = d12v_dec_crc(&w->dec, w->frame.layer, buf, w->seg->Width, w->seg->Height, 1u, &crc);
      if (SUCCEEDED(hr)) {
         *normal = crc == w->want_crc;
         snprintf(desc, cap, "crc=0x%08X want=0x%08X", crc, w->want_crc);
      }
   } else {
      unsigned checked = 0, bad = 0;

      buf = d12v_vp_rig_read(&w->vpe, &w->vcfg, &w->rig);
      if (buf == NULL)
         return FAILED(w->rig.hr) ? w->rig.hr : E_FAIL;
      bytes = d12v_pure_vp_bytes(w->vcfg.out_fmt, w->vcfg.ow, w->vcfg.oh);
      for (UINT y = 0; y < w->vcfg.oh; y++)
         for (UINT x = 0; x < w->vcfg.ow; x++) {
            uint8_t want[3];
            uint32_t got[3], a;

            if (!d12v_pure_vp_expect(&w->vcfg, 0.0f, 1.0f, x, y, want))
               continue;
            d12v_pure_vp_got(w->vcfg.out_fmt, w->vcfg.ow, w->vcfg.oh, buf, x, y, got, &a);
            checked++;
            bad += d12v_pure_vp_beyond(got[0], want[0]) || d12v_pure_vp_beyond(got[1], want[1]) ||
                   d12v_pure_vp_beyond(got[2], want[2]);
         }
      *normal = checked != 0u && bad == 0u;
      snprintf(desc, cap, "block_centers=%u beyond_tolerance=%u", checked, bad);
   }
   if (SUCCEEDED(hr))
      for (size_t i = 0; i < bytes; i++)
         *changed += buf[i] != D12V_AUX_FILL;
   free(buf);
   return hr;
}

static void
d12v_vaux_predication(D12V_CTX *c)
{
   static const uint64_t values[2] = { 0u, 1u };
   ID3D12Resource *pred = NULL;
   uint64_t *map = NULL;
   D12V_AUX_WORK *w;
   unsigned worked = 0;
   HRESULT hr;

   if (!d12v_aux_any_area(c))
      return;
   hr = d12p_buffer_create(c->dev, D3D12_HEAP_TYPE_UPLOAD, sizeof(values), D3D12_RESOURCE_FLAG_NONE, &pred);
   if (SUCCEEDED(hr))
      hr = pred->lpVtbl->Map(pred, 0, NULL, (void **)&map);
   if (FAILED(hr)) {
      d12v_reject(c, "predication_buffer", hr);
      d12v_aux_release(pred);
      return;
   }
   memcpy(map, values, sizeof(values));
   pred->lpVtbl->Unmap(pred, 0, NULL);
   w = (D12V_AUX_WORK *)malloc(sizeof(*w));
   if (w == NULL) {
      d12v_fail(c, "step=host_memory (%zu bytes)", sizeof(*w));
      d12v_aux_release(pred);
      return;
   }
   for (unsigned k = 0; k < D12V_AUX_KINDS; k++) {
      const char *tn = d12v_list_type_name(d12v_aux_types[k]);

      if (!d12v_aux_area(c, k)) {
         d12v_line(c, "type=%s skipped area=0", tn);
         continue;
      }
      if (!d12v_aux_work_open(c, k, w) || !w->has_work) {
         d12v_aux_work_close(w);
         continue;
      }
      worked++;
      for (unsigned v = 0; v < 2u; v++) {
         const char *step = NULL;
         size_t changed = 0;
         int normal = 0;
         char desc[160] = "";

         hr = d12v_aux_prefill(w, &step);
         if (FAILED(hr)) {
            step = step != NULL ? step : "prefill";
         } else if (FAILED(hr = d12v_aux_work_stage(w, &step))) {
            step = step != NULL ? step : "stage";
         } else if (FAILED(hr = d12v_queue_begin(w->q))) {
            step = w->q->step;
         } else {
            d12v_aux_predicate(w->q, pred, (UINT64)v * 8u);
            d12v_aux_work_record(w);
            d12v_aux_predicate(w->q, NULL, 0);
            hr = d12v_queue_finish(w->q);
            if (FAILED(hr))
               step = w->q->step != NULL ? w->q->step : "execute";
            else if (FAILED(hr = d12v_aux_outcome(w, &changed, &normal, desc, sizeof(desc))))
               step = "readback";
         }
         if (step != NULL || FAILED(hr)) {
            d12v_line(c, "type=%s predicate=%u step=%s hr=0x%08lx", tn, (unsigned)values[v], step != NULL ? step : "?",
                      (unsigned long)hr);
            d12v_reject(c, step != NULL ? step : "predication", hr);
            break;
         }
         d12v_line(c, "type=%s predicate=%u op=EQUAL_ZERO expect=%s bytes_not_0xA5=%zu %s", tn, (unsigned)values[v],
                   v == 0u ? "skipped" : "performed", changed, desc);
         if (v == 0u && changed != 0u)
            d12v_fail(c, "type=%s predicate=0 work was not skipped: %zu byte(s) differ from 0xA5 (%s)", tn, changed, desc);
         if (v == 1u && !normal)
            d12v_fail(c, "type=%s predicate=1 work did not run normally: %s bytes_not_0xA5=%zu", tn, desc, changed);
      }
      d12v_aux_work_close(w);
      if (g_vrebuild != NULL)
         break; /* 设备须重建：其余类别不再在这台设备上运行 */
   }
   free(w);
   d12v_aux_release(pred);
   if (worked == 0u)
      d12v_skip(c, "reason=no_work (no decode, process or encode work could be set up)");
}

/* ---- 组 ----------------------------------------------------------------------- */

static const D12V_SUBTEST d12v_vaux_tests[] = {
   { "vaux_queue", d12v_vaux_queue },
   { "vaux_wbi", d12v_vaux_wbi },
   { "vaux_timestamp", d12v_vaux_timestamp },
   { "vaux_decode_stats", d12v_vaux_decode_stats },
   { "vaux_resolve", d12v_vaux_resolve },
   { "vaux_predication", d12v_vaux_predication },
};

static const D12V_GROUP d12v_vaux_group = {
   "-vaux",
   d12v_vaux_tests,
   (unsigned)(sizeof(d12v_vaux_tests) / sizeof(d12v_vaux_tests[0])),
};

#endif /* D3D12PROBE_VAUX_H */
