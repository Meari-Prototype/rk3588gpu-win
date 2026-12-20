/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_vconf.h —— -via d3d12：一致性码流经 ID3D12VideoDecodeCommandList::DecodeFrame 解码（模块文档
 * docs\video\testing\d3d12probe-video\ 与 docs\video\testing\conformance\）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：VID-TEST-D12V
 *
 * 本文件是 d3d12probe.c 的一部分，在 d3d12probe_vdec.h 之后被包含，不单独编译。全部离屏：建 D3D12 设备、
 * 视频设备与视频队列，解码输出读回算 MD5，不建交换链、不开窗口、不绘制。
 *
 * 帧循环在 vdecprobe 的 vdecprobe_confrun.h（d3d12probe_vpure.h 包含它的纯逻辑）：建段、逐帧准备 DXVA 结构、
 * 输出过程、裁剪与 MD5 都在那里，vdecprobe 的 -via d3d11 用同一份。本头只做后端：
 *   - Open：每个子段一个解码会话（d3d12probe_vdec.h 的 D12V_DEC：解码器、按子段最大编码尺寸建的解码器堆、
 *     输出与参考共用的纹理数组、解码队列、直接队列与码流缓冲）与一块读回缓冲；
 *   - Submit：一帧经 d12v_dec_frame 解进纹理数组里与 DXVA 表面号相同的那一层；场对的第二场与第一场是同一层，
 *     两次 DecodeFrame 写同一个输出子资源，中间不读回；
 *   - View：d12v_dec_read 把一层读回成紧凑排列，按 d12v_pure_vconf_frame 交出 VDC_FRAME；
 *   - Close：段末关闭各子段的会话（跨子段读旧子段的表面要求这些会话留到段末，不能在子段结束时关闭）。
 * 入口 d12v_vconf_run 选适配器、建设备、读参照、调 VcrRunFile、写 CONF 行。
 *
 * 规则（docs\video\testing\d3d12probe-video\design.md 的"一致性码流经 D3D12 解码"）：
 *   - 适配器：缺省取枚举次序里第一个本驱动的适配器（d12v_pure_own_adapter）；给了 -Luid 时取这个 LUID 的
 *     适配器；都没有时这一段记 error，原因列出枚举到的适配器。一次运行只用一个适配器。
 *   - 每个子段一个解码器堆，按子段最大编码尺寸建：本驱动不置 ALLOW_RESOLUTION_CHANGE_ON_NON_KEY_FRAME，
 *     参考用的堆必须与当前帧的堆是同一个，小尺寸帧解进大的堆（mesa 上游 d3d12_video_dec.cpp 的"只增不减"）。
 *   - 结论：DECODE_SUPPORT 没有置 SUPPORTED、要求 REFERENCE_ONLY 分配、建解码器或解码器堆回 E_INVALIDARG、
 *     一帧的码流大于码流缓冲记 unsupported；其余建对象、提交、执行、等栅栏与读回失败记 error，原因写哪一步与
 *     hr，设备被移除时另写移除原因。
 *   - 别家显卡的小尺寸护栏（d12v_pure_vconf_guard）：不是本驱动的适配器上，子段的解码宽或高小于 196 时不建
 *     任何对象，记 unsupported。
 *   - 解码时不做格式转换（ConversionArguments.Enable 恒为 FALSE），输出层就是参考层。
 */
#ifndef D3D12PROBE_VCONF_H
#define D3D12PROBE_VCONF_H

/* ---- 运行参数（main 解析后写入） -------------------------------------------- */

static const char *g_vvia;       /* -via 的取值；NULL = 没给 */
static const char *g_vfile;      /* -file 的码流路径 */
static uint32_t g_vfile_codec;   /* -h264、-hevc、-vp9、-av1 选的格式（VCF_CODEC_*），0 = 没给 */
static unsigned g_vfile_groups;  /* 给了几个格式组开关 */
static const char *g_vmd5;       /* -md5 的逐帧清单 */
static const char *g_vmd5all;    /* -md5all 的整段摘要 */
static uint32_t g_vobu;          /* -obu 的取值（VPA_UNIT_*），0 = 没给 */
static const char *g_vsave;      /* -save 的目录 */

/* -obu 与文件头是否相符（与 vdecprobe 的 VpAv1ObuContainerOk 同一规则）：两种 .obu 封装扩展名相同、都没有文件头，
 * 读法只能由 -obu 给出；IVF（DKIF）与 Matroska（EBML 头）由文件头认，再给 -obu 是用法错误，向标准错误写原因并
 * 返回 0。没给 -obu 或文件打不开时返回 1（打不开由建段写原因）。 */
static int
d12v_vconf_obu_container_ok(const char *path, uint32_t obu)
{
   FILE *fp;
   uint8_t head[4];
   size_t got;

   if (obu == 0u || path == NULL || path[0] == '\0')
      return 1;
   fp = fopen(path, "rb");
   if (fp == NULL)
      return 1;
   got = fread(head, 1u, sizeof(head), fp);
   fclose(fp);
   if (got != sizeof(head))
      return 1;
   if (memcmp(head, "DKIF", 4u) == 0) {
      fprintf(stderr, "d3d12probe: -obu reads an OBU stream, \"%s\" is an IVF file (an IVF stream needs no -obu)\n",
              path);
      return 0;
   }
   if (head[0] == 0x1Au && head[1] == 0x45u && head[2] == 0xDFu && head[3] == 0xA3u) {
      fprintf(stderr, "d3d12probe: -obu reads an OBU stream, \"%s\" is a Matroska file (a Matroska stream needs no "
                      "-obu)\n",
              path);
      return 0;
   }
   return 1;
}

/* ---- 后端 ---------------------------------------------------------------------- */

/* 一个子段的解码会话与读回缓冲 */
typedef struct D12V_VCONF_SUB {
   int open;
   uint32_t format; /* VCR_FMT_* */
   D12V_DEC dec;
   uint8_t *buf;    /* 一层的紧凑读回（dec.lay.packed_bytes 字节） */
} D12V_VCONF_SUB;

/* 后端的上下文：设备与各子段的会话 */
typedef struct D12V_VCONF {
   D12V_CTX *c;
   const char *name; /* 段名（INFO 行用） */
   D12V_VCONF_SUB subs[VCR_MAX_SUBS];
} D12V_VCONF;

/* 设备被移除时把移除原因接在 why 末尾 */
static void
d12v_vconf_removed(const D12V_VCONF *v, char *why, size_t cap)
{
   const HRESULT removed = v->c->dev != NULL ? v->c->dev->lpVtbl->GetDeviceRemovedReason(v->c->dev) : S_OK;
   const size_t used = strlen(why);

   if (removed != S_OK && used + 1u < cap)
      snprintf(why + used, cap - used, "; the device was removed, GetDeviceRemovedReason=0x%08lx",
               (unsigned long)removed);
}

/* 会话的一步失败的原因：哪一步与 hr；栅栏等待超时另写上限 */
static void
d12v_vconf_step_why(const D12V_VCONF *v, const D12V_DEC *d, HRESULT hr, char *why, size_t cap)
{
   const char *step = d->step != NULL ? d->step : "decode";
   const HRESULT h = d->step != NULL ? d->hr : hr;

   if (h == D12V_HR_TIMEOUT)
      snprintf(why, cap, "%s: the fence wait timed out after %u ms (hr=0x%08lx)", step, D12V_WAIT_MS,
               (unsigned long)h);
   else
      snprintf(why, cap, "%s returned 0x%08lx", step, (unsigned long)h);
   d12v_vconf_removed(v, why, cap);
}

static uint32_t
d12v_vconf_open(void *ctx, const VCR_SUB *s, char *why, size_t cap)
{
   D12V_VCONF *v = (D12V_VCONF *)ctx;
   D12V_VCONF_SUB *sub;
   GUID profile;
   DXGI_FORMAT fmt = DXGI_FORMAT_UNKNOWN;
   const char *prof = VcrDxvaName(s->Profile.Dxva);
   const char *fmt_name = VcrFormatName(s->Profile.Format);
   UINT64 cap_bytes;
   int rc;

   if (s->Sub >= VCR_MAX_SUBS || s->Surfaces == 0u || s->Surfaces > D12V_DEC_MAX_LAYERS) {
      snprintf(why, cap, "sub-segment %u with %u surface(s) is outside the backend tables (%u sub-segments, %u layers)",
               (unsigned)s->Sub, (unsigned)s->Surfaces, (unsigned)VCR_MAX_SUBS, (unsigned)D12V_DEC_MAX_LAYERS);
      return VCF_ERROR;
   }
   sub = &v->subs[s->Sub];
   if (sub->open) {
      snprintf(why, cap, "sub-segment %u is opened twice", (unsigned)s->Sub);
      return VCF_ERROR;
   }
   if (!d12v_pure_vconf_guard(s->Width, s->Height, v->c->own, why, cap))
      return VCF_UNSUPPORTED;
   if (!d12v_pure_vconf_profile(s->Profile.Dxva, s->Profile.Format, &profile, &fmt)) {
      snprintf(why, cap, "%s %s has no D3D12 decode profile in this backend", prof, fmt_name);
      return VCF_ERROR;
   }
   cap_bytes = d12v_pure_vconf_stream_cap(s->MaxStreamBytes);
   sub->open = 1;
   sub->format = s->Profile.Format;
   rc = d12v_dec_open(v->c, &profile, fmt, s->Width, s->Height, s->Surfaces, cap_bytes, &sub->dec);
   if (rc == D12V_DEC_UNSUPPORTED || rc == D12V_DEC_REF_ONLY) {
      snprintf(why, cap, "%s %s %ux%u: DECODE_SUPPORT SupportFlags=0x%x ConfigurationFlags=0x%x DecodeTier=%u%s", prof,
               fmt_name, (unsigned)s->Width, (unsigned)s->Height, (unsigned)sub->dec.support.SupportFlags,
               (unsigned)sub->dec.support.ConfigurationFlags, (unsigned)sub->dec.support.DecodeTier,
               rc == D12V_DEC_REF_ONLY ? " (REFERENCE_ONLY_ALLOCATIONS_REQUIRED: this backend decodes into the "
                                         "reference texture array)"
                                       : " (not SUPPORTED)");
      return VCF_UNSUPPORTED;
   }
   if (rc != D12V_DEC_OK) {
      const int invalid = sub->dec.hr == E_INVALIDARG && sub->dec.step != NULL &&
                          (strcmp(sub->dec.step, "create_decoder") == 0 ||
                           strcmp(sub->dec.step, "create_decoder_heap") == 0);

      snprintf(why, cap, "%s %s %ux%u, %u layer(s): ", prof, fmt_name, (unsigned)s->Width, (unsigned)s->Height,
               (unsigned)s->Surfaces);
      d12v_vconf_step_why(v, &sub->dec, E_FAIL, why + strlen(why), cap - strlen(why));
      return invalid ? VCF_UNSUPPORTED : VCF_ERROR;
   }
   sub->buf = (uint8_t *)malloc((size_t)sub->dec.lay.packed_bytes);
   if (sub->buf == NULL) {
      snprintf(why, cap, "out of memory for the %llu-byte readback buffer", (unsigned long long)sub->dec.lay.packed_bytes);
      return VCF_ERROR;
   }
   printf("INFO %s: sub %u frames %u-%u: %s %s decoder %ux%u texture %ux%ux%u flags=0x%x tier=%u stream_cap=%llu\n",
          v->name, (unsigned)s->Sub, (unsigned)s->FirstDecode, (unsigned)s->LastDecode, prof, fmt_name,
          (unsigned)s->Width, (unsigned)s->Height, (unsigned)sub->dec.tex_width, (unsigned)sub->dec.tex_height,
          (unsigned)sub->dec.layers, (unsigned)sub->dec.support.ConfigurationFlags,
          (unsigned)sub->dec.support.DecodeTier, (unsigned long long)cap_bytes);
   return VCF_PASS;
}

static uint32_t
d12v_vconf_submit(void *ctx, const VCR_SUBMIT *s, char *why, size_t cap)
{
   D12V_VCONF *v = (D12V_VCONF *)ctx;
   D12V_VCONF_SUB *sub;
   D12V_DEC_FRAME f;
   HRESULT hr;

   if (s->Sub >= VCR_MAX_SUBS || !v->subs[s->Sub].open || s->Surface >= v->subs[s->Sub].dec.layers) {
      snprintf(why, cap, "surface %u of sub-segment %u has no texture layer", (unsigned)s->Surface, (unsigned)s->Sub);
      return VCF_ERROR;
   }
   sub = &v->subs[s->Sub];
   if ((UINT64)s->DataBytes > sub->dec.stream_cap) {
      snprintf(why, cap, "the bitstream buffer holds %llu bytes and the frame has %u",
               (unsigned long long)sub->dec.stream_cap, (unsigned)s->DataBytes);
      return VCF_UNSUPPORTED;
   }
   memset(&f, 0, sizeof(f));
   f.pic = s->Pic;
   f.pic_bytes = s->PicBytes;
   f.qm = (s->Qm != NULL && s->QmBytes > 0u) ? s->Qm : NULL;
   f.qm_bytes = f.qm != NULL ? s->QmBytes : 0u;
   f.slices = (s->Slices != NULL && s->SliceBytes > 0u) ? s->Slices : NULL;
   f.slice_bytes = f.slices != NULL ? s->SliceBytes : 0u;
   f.stream = s->Data;
   f.stream_bytes = s->DataBytes;
   f.offset = 0;
   f.layer = s->Surface;
   sub->dec.step = NULL;
   sub->dec.hr = S_OK;
   hr = d12v_dec_frame(&sub->dec, &f);
   if (FAILED(hr)) {
      d12v_vconf_step_why(v, &sub->dec, hr, why, cap);
      return VCF_ERROR;
   }
   return VCF_PASS;
}

static uint32_t
d12v_vconf_view(void *ctx, uint32_t sub_index, uint32_t surface, uint32_t decode, VDC_FRAME *frame, char *why,
                size_t cap)
{
   D12V_VCONF *v = (D12V_VCONF *)ctx;
   D12V_VCONF_SUB *sub;
   HRESULT hr;

   (void)decode;
   if (sub_index >= VCR_MAX_SUBS || !v->subs[sub_index].open || surface >= v->subs[sub_index].dec.layers) {
      snprintf(why, cap, "surface %u of sub-segment %u has no texture layer", (unsigned)surface, (unsigned)sub_index);
      return VCF_ERROR;
   }
   sub = &v->subs[sub_index];
   sub->dec.step = NULL;
   sub->dec.hr = S_OK;
   hr = d12v_dec_read(&sub->dec, surface, sub->buf);
   if (FAILED(hr)) {
      d12v_vconf_step_why(v, &sub->dec, hr, why, cap);
      return VCF_ERROR;
   }
   if (!d12v_pure_vconf_frame(sub->buf, sub->dec.lay.rows[0], sub->dec.lay.row_bytes[0], sub->dec.lay.row_bytes[1],
                              sub->dec.tex_width, sub->dec.tex_height, sub->format, frame, why, cap))
      return VCF_ERROR;
   return VCF_PASS;
}

static void
d12v_vconf_close(void *ctx)
{
   D12V_VCONF *v = (D12V_VCONF *)ctx;

   for (unsigned k = 0; k < VCR_MAX_SUBS; k++) {
      D12V_VCONF_SUB *sub = &v->subs[k];

      if (!sub->open)
         continue;
      d12v_dec_close(&sub->dec);
      free(sub->buf);
      memset(sub, 0, sizeof(*sub));
   }
}

static void
d12v_vconf_line(void *ctx, uint32_t kind, const char *name, const char *text)
{
   (void)ctx;
   if (kind == VCR_LINE_INFO)
      printf("INFO %s: %s\n", name, text);
   else if (kind == VCR_LINE_PASS)
      d12p_test(name, 1, "");
   else if (kind == VCR_LINE_SKIP)
      printf("TEST %-12s SKIP %s\n", name, text);
   else
      d12p_test(name, 0, text);
}

/* 一段的 CONF 行（不进入帧循环就结束的段：参照读不进、没有适配器、建不成设备）：先写 <段名>-init 的 FAIL，
 * 再写 result=error 的 CONF 行，与 vdecprobe 的直通方式同一写法。 */
static void
d12v_vconf_early(const char *name, uint32_t codec, const char *why)
{
   char init[160];
   VCF_CONF conf;

   snprintf(init, sizeof(init), "%s-init", name);
   d12p_test(init, 0, why);
   memset(&conf, 0, sizeof(conf));
   conf.Name = name;
   conf.Codec = codec;
   conf.Result = VCF_ERROR;
   conf.FirstBad = VCF_NO_INDEX;
   conf.Reason = why;
   VcfWriteConf(&conf);
}

/* 选适配器：给了 -Luid 时取这个 LUID 的硬件适配器，否则取枚举次序里第一个本驱动的适配器。找到时写 *idx、
 * *own 并返回 1；找不到时 why 写原因与枚举到的各适配器（说明、厂商号、类型位、own），返回 0。 */
static int
d12v_vconf_pick(unsigned *idx, int *own, char *why, size_t cap)
{
   char list[480];

   list[0] = '\0';
   for (unsigned i = 0; i < g_nad; i++) {
      uint32_t bits = 0;
      const ULONG st = g_ad[i].software ? 1u : d12v_adapter_type_bits(g_ad[i].luid, &bits);
      const int is_own = !g_ad[i].software && d12v_pure_own_adapter(g_ad[i].desc, g_ad[i].ven, st == 0u, bits);
      char one[200];

      snprintf(one, sizeof(one), "a%u \"%s\" ven=0x%x luid=%x:%x type_bits=0x%x software=%d own=%d", i + 1u,
               g_ad[i].desc, g_ad[i].ven, (unsigned)g_ad[i].luid.HighPart, (unsigned)g_ad[i].luid.LowPart,
               (unsigned)bits, g_ad[i].software, is_own);
      d12v_append(list, sizeof(list), "; ", one);
      if (g_ad[i].software)
         continue;
      if (g_vluid_given ? ((uint32_t)g_ad[i].luid.HighPart == g_vluid_hi && (uint32_t)g_ad[i].luid.LowPart == g_vluid_lo)
                        : is_own) {
         *idx = i;
         *own = is_own;
         return 1;
      }
   }
   if (g_vluid_given)
      snprintf(why, cap, "no hardware adapter with luid=%x:%x among the enumerated adapters (%s)", (unsigned)g_vluid_hi,
               (unsigned)g_vluid_lo, list[0] != '\0' ? list : "none");
   else
      snprintf(why, cap, "no adapter of this driver among the enumerated adapters (%s); give -Luid <high>:<low> to "
                         "decode on another GPU",
               list[0] != '\0' ? list : "none");
   return 0;
}

/*
 * -via d3d12：一段码流经 D3D12 视频解码，写一行 CONF。参照（-md5、-md5all）在找适配器之前读入：参照文件错是
 * 输入错误，与驱动无关，电脑上就应报出。
 */
static void
d12v_vconf_run(PfnD3D12CreateDevice create12)
{
   char name[128];
   char why[640];
   VDC_EXPECT expect;
   D12V_CTX c;
   D12V_VCONF *v = NULL;
   VCR_OUT *out = NULL;
   VCR_BACKEND b;
   VCR_ARGS args;
   HRESULT create_hr = S_OK, qi_hr = S_OK;
   unsigned idx = 0;
   int own = 0;

   VdcSegmentName(g_vfile, name, sizeof(name));
   why[0] = '\0';
   if (VcrExpectLoad(g_vmd5, g_vmd5all, &expect, why, sizeof(why)) == 0) {
      d12v_vconf_early(name, g_vfile_codec, why);
      VcrExpectFree(&expect);
      return;
   }
   if (!d12v_vconf_pick(&idx, &own, why, sizeof(why))) {
      d12v_vconf_early(name, g_vfile_codec, why);
      VcrExpectFree(&expect);
      return;
   }
   memset(&c, 0, sizeof(c));
   c.idx = idx + 1u;
   c.ad = &g_ad[idx];
   c.own = own;
   c.test = "vconf";
   printf("INFO %s: via d3d12 adapter \"%s\" luid=0x%08x:0x%08x this-driver=%d\n", name, g_ad[idx].desc,
          (unsigned)g_ad[idx].luid.HighPart, (unsigned)g_ad[idx].luid.LowPart, own);
   g_vrebuild = NULL;
   if (!d12v_device_open(create12, &c, "vconf", &create_hr, &qi_hr)) {
      if (c.dev == NULL)
         snprintf(why, sizeof(why), "D3D12CreateDevice on a%u returned 0x%08lx", c.idx, (unsigned long)create_hr);
      else
         snprintf(why, sizeof(why), "QueryInterface(ID3D12VideoDevice) on a%u returned 0x%08lx", c.idx,
                  (unsigned long)qi_hr);
      d12p_debug_drain(c.dev);
      d12v_device_release(&c);
      d12v_vconf_early(name, g_vfile_codec, why);
      VcrExpectFree(&expect);
      return;
   }
   d12p_debug_drain(c.dev);
   v = (D12V_VCONF *)calloc(1u, sizeof(D12V_VCONF));
   out = (VCR_OUT *)calloc(1u, sizeof(VCR_OUT));
   if (v == NULL || out == NULL) {
      snprintf(why, sizeof(why), "out of memory for %u bytes of backend state",
               (unsigned)(sizeof(D12V_VCONF) + sizeof(VCR_OUT)));
      d12v_vconf_early(name, g_vfile_codec, why);
   } else {
      v->c = &c;
      v->name = name;
      memset(&b, 0, sizeof(b));
      b.Ctx = v;
      b.Open = d12v_vconf_open;
      b.Submit = d12v_vconf_submit;
      b.View = d12v_vconf_view;
      b.Close = d12v_vconf_close;
      b.Line = d12v_vconf_line;
      memset(&args, 0, sizeof(args));
      args.Codec = g_vfile_codec;
      args.Path = g_vfile;
      args.Obu = g_vobu;
      args.SaveDir = (g_vsave != NULL && g_vsave[0] != '\0') ? g_vsave : NULL;
      (void)VcrRunFile(&args, &expect, &b, out);
      d12p_debug_drain(c.dev);
      VcfWriteConf(&out->Conf);
      d12v_vconf_close(v);
   }
   free(v);
   free(out);
   VcrExpectFree(&expect);
   d12v_device_release(&c);
}

#endif /* D3D12PROBE_VCONF_H */
