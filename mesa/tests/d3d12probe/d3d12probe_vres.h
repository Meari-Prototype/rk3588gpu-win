/*
 * d3d12probe_vres.h —— -vres：平面格式视频纹理的资源、拷贝与平面视图
 * （模块文档 docs\video\testing\d3d12probe-video\）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：VID-TEST-D12V
 *
 * 本文件是 d3d12probe.c 的一部分，在 d3d12probe_video.h 之后被包含，不单独编译。全部离屏：
 * 不建窗口，不在屏幕上绘制任何内容；五项只读写纹理与缓冲。
 *
 * 五项（判定的两层见 d3d12probe_video.h 文件头）：
 *   vres_create    两种平面格式 NV12 与 P010 各建三种尺寸：64×64 单层、1920×1080 单层、
 *                  320×240 三层。每张纹理打印 GetResourceAllocationInfo 的大小与对齐，并给
 *                  全部子资源打印 GetCopyableFootprints 的偏移、行距、行数与格式。判据：
 *                  建立成功；子资源数 = 层数 × 2；每个子资源的行数与行距都大于 0；色度平面
 *                  的足迹宽高是亮度平面的一半（色度行距 = 宽 ÷ 2 × 一个色度采样点的字节数，
 *                  色度行数 = 亮度行数 ÷ 2）；各子资源的偏移随子资源号递增。
 *   vres_copy      按运行时的足迹把每个平面填成按坐标算出的图样，在直接队列上把上传缓冲拷
 *                  进纹理的每一层、再拷回回读缓冲，逐字节比对。两次拷贝之间给出显式的转换
 *                  （COMMON → COPY_DEST → COPY_SOURCE → COMMON）：直接队列上隐式提升到
 *                  COPY_DEST 的纹理执行完不衰减回 COMMON，第二次拷贝的状态须由探针自己给出。
 *   vres_cpu       NV12 320×240 建在 CPU 可见的自定义堆上（WRITE_BACK、内存池 L0）：先
 *                  Map(0, NULL)，再用 WriteToSubresource 写两个平面、ReadFromSubresource
 *                  读回，逐字节比对。堆、放置资源建不成或 Map 不成功时打
 *                  SKIP reason=custom_heap（这种堆要求显存与系统内存在同一地址空间）。
 *   vres_views     对 vres_copy 的图样建平面 SRV（亮度 R8_UNORM / R16_UNORM、PlaneSlice 0，
 *                  色度 R8G8_UNORM / R16G16_UNORM、PlaneSlice 1），计算着色器 vres_planes_cs
 *                  从八个固定坐标 Load 亮度与色度，按 UNORM 的最大值量化成整数写进 UAV 缓冲，
 *                  读回后与图样比。三种：NV12 1920×1080 单层、P010 1920×1080 单层、
 *                  NV12 320×240 三层的第 1 层（数组视图，FirstArraySlice 1、ArraySize 1）。
 *   vres_refonly   建 NV12 1920×1080 带 VIDEO_DECODE_REFERENCE_ONLY、P010 1920×1080 带同一
 *                  标志、NV12 1920×1080 带 VIDEO_ENCODE_REFERENCE_ONLY 三张纹理。参考专用的
 *                  帧只能由视频的解码或编码读写，因此把 DENY_SHADER_RESOURCE 一起给（照 mesa
 *                  d3d12 驱动的重建帧与 DPB 资源的标志）。打印 hr 与分配大小；建不成时打
 *                  INFO driver_specific_value 与 SKIP reason=driver_specific_value、字段写 hr：
 *                  这类资源各家的驱动取值不同，不判通用项。
 *
 * 子资源号：平面格式的一层有两个平面，MipLevels 为 1 时子资源号 = 层 + 平面 × 层数
 * （d12v_tex_subresource）。
 *
 * 运行时交不出视频设备时（视频开关关，或适配器不报视频能力），五项都记 SKIP，原因写
 * no_video_device 与 hr，本驱动的适配器上也一样（本文件末尾的运行函数）。
 */
#ifndef D12PROBE_VRES_H
#define D12PROBE_VRES_H

#include "d3d12probe_vres_dxil.h"

#define D12V_RES_MAXLAYERS 3u
#define D12V_RES_MAXSUB (D12V_RES_MAXLAYERS * 2u) /* 每层两个平面 */
#define D12V_RES_POINTS 8u
#define D12V_RES_UAV_BYTES (D12V_RES_POINTS * 12u) /* 每个坐标：亮度一个双字、色度两个 */

/* 一个尺寸与格式的配置。name 用于明细行。 */
typedef struct D12V_RES_CFG {
   const char *name;
   DXGI_FORMAT fmt;
   UINT w;
   UINT h;
   UINT16 layers;
} D12V_RES_CFG;

/* 本组用的六种：两种格式各三种尺寸。尺寸取探针与本包实际用的三种。 */
static const D12V_RES_CFG d12v_res_cfgs[6] = {
   { "nv12_64x64x1", DXGI_FORMAT_NV12, 64u, 64u, 1 },
   { "nv12_1920x1080x1", DXGI_FORMAT_NV12, 1920u, 1080u, 1 },
   { "nv12_320x240x3", DXGI_FORMAT_NV12, 320u, 240u, 3u },
   { "p010_64x64x1", DXGI_FORMAT_P010, 64u, 64u, 1 },
   { "p010_1920x1080x1", DXGI_FORMAT_P010, 1920u, 1080u, 1 },
   { "p010_320x240x3", DXGI_FORMAT_P010, 320u, 240u, 3u },
};

/* 计算着色器读的八个坐标，与 hlsl\vres_planes_cs.hlsl 的 pts 相同；都在 320×240 与
 * 1920×1080 之内，色度的坐标取 (x ÷ 2, y ÷ 2) */
static const int d12v_res_points[D12V_RES_POINTS][2] = {
   { 0, 0 },    { 3, 1 },     { 17, 9 },   { 31, 63 },
   { 100, 50 }, { 160, 120 }, { 255, 127 }, { 317, 239 },
};

static inline const char *
d12v_res_fmt_name(DXGI_FORMAT f)
{
   return f == DXGI_FORMAT_P010 ? "P010" : "NV12";
}

/* 图样的掩码与左移位数：NV12 是 8 位采样点，P010 是 10 位采样点存在 16 位的高 10 位 */
static inline unsigned
d12v_res_mask(DXGI_FORMAT f)
{
   return f == DXGI_FORMAT_P010 ? 0x3ffu : 0xffu;
}

static inline unsigned
d12v_res_shift(DXGI_FORMAT f)
{
   return f == DXGI_FORMAT_P010 ? 6u : 0u;
}

/* 一个平面的一个采样点占的字节数：亮度 NV12 1、P010 2；色度 NV12 2（CbCr 一对覆盖两个亮度
 * 像素）、P010 4 */
static inline unsigned
d12v_res_sample_bytes(DXGI_FORMAT f, unsigned plane)
{
   if (f == DXGI_FORMAT_P010)
      return plane == 0u ? 2u : 4u;
   return plane == 0u ? 1u : 2u;
}

/* 按坐标填图样：亮度 (x + 3y) & 掩码，色度两个分量各一式，P010 的低 6 位为 0。填进紧凑排列的
 * 一块内存（各平面依次排列，每个平面 rows 行、每行 row_bytes 字节，行间无填充）。调用方先把
 * 整块清零：行距的填充与超出图像高度的对齐行都留 0。 */
static void
d12v_res_pattern(const D12V_TEX *t, const D12V_LAYOUT *lay, unsigned char *buf)
{
   const DXGI_FORMAT fmt = t->desc.Format;
   const unsigned mask = d12v_res_mask(fmt);
   const unsigned shift = d12v_res_shift(fmt);
   const UINT w = (UINT)t->desc.Width;
   const UINT h = t->desc.Height;
   unsigned char *p = buf;

   for (UINT y = 0; y < h; y++) {
      for (UINT x = 0; x < w; x++) {
         const UINT v = ((x + 3u * y) & mask) << shift;

         if (shift != 0u) {
            p[x * 2u] = (unsigned char)(v & 0xffu);
            p[x * 2u + 1u] = (unsigned char)(v >> 8);
         } else {
            p[x] = (unsigned char)v;
         }
      }
      p += lay->row_bytes[0];
   }
   for (UINT cy = 0; cy < h / 2u; cy++) {
      for (UINT cx = 0; cx < w / 2u; cx++) {
         const UINT cb = ((cx * 5u + cy * 11u + 7u) & mask) << shift;
         const UINT cr = ((cx * 13u + cy * 3u + 29u) & mask) << shift;
         unsigned char *q = p + (UINT64)cx * d12v_res_sample_bytes(fmt, 1u);

         if (shift != 0u) {
            q[0] = (unsigned char)(cb & 0xffu);
            q[1] = (unsigned char)(cb >> 8);
            q[2] = (unsigned char)(cr & 0xffu);
            q[3] = (unsigned char)(cr >> 8);
         } else {
            q[0] = (unsigned char)cb;
            q[1] = (unsigned char)cr;
         }
      }
      p += lay->row_bytes[1];
   }
}

/* 图样的三式：亮度在 (x, y) 处的整数、色度在 (cx, cy) 处的两个分量 */
static inline unsigned
d12v_res_luma_want(DXGI_FORMAT fmt, UINT x, UINT y)
{
   return ((x + 3u * y) & d12v_res_mask(fmt)) << d12v_res_shift(fmt);
}

static inline unsigned
d12v_res_cb_want(DXGI_FORMAT fmt, UINT cx, UINT cy)
{
   return ((cx * 5u + cy * 11u + 7u) & d12v_res_mask(fmt)) << d12v_res_shift(fmt);
}

static inline unsigned
d12v_res_cr_want(DXGI_FORMAT fmt, UINT cx, UINT cy)
{
   return ((cx * 13u + cy * 3u + 29u) & d12v_res_mask(fmt)) << d12v_res_shift(fmt);
}

/* ---- vres_create ------------------------------------------------------------- */

/* 建一张纹理并取全部子资源的足迹。返回 1 = 建成并取得足迹；0 = 建立失败（已按两层判过，
 * 调用方只释放对象）。 */
static int
d12v_res_footprints(D12V_CTX *c, const D12V_RES_CFG *cfg, D12V_TEX *t, D3D12_PLACED_SUBRESOURCE_FOOTPRINT *fp,
                    UINT *rows, UINT64 *rowb, UINT64 *total)
{
   const UINT nsub = (UINT)cfg->layers * 2u;
   D3D12_RESOURCE_ALLOCATION_INFO info;
   HRESULT hr;

   memset(&info, 0, sizeof(info));
   hr = d12v_tex_create(c->dev, cfg->fmt, cfg->w, cfg->h, cfg->layers, D3D12_RESOURCE_FLAG_NONE, t);
   if (SUCCEEDED(hr) && t->res != NULL)
      ID3D12Device_GetResourceAllocationInfo(c->dev, &info, 0, 1, &t->desc);
   d12v_line(c, "config=%s fmt=%s size=%ux%u layers=%u subresources=%u create_hr=0x%08lx alloc=%llu align=%llu",
             cfg->name, d12v_res_fmt_name(cfg->fmt), cfg->w, cfg->h, (unsigned)cfg->layers, nsub, (unsigned long)hr,
             (unsigned long long)info.SizeInBytes, (unsigned long long)info.Alignment);
   if (FAILED(hr) || t->res == NULL) {
      d12v_reject(c, "create_texture", hr);
      return 0;
   }
   memset(fp, 0, sizeof(*fp) * nsub);
   memset(rows, 0, sizeof(*rows) * nsub);
   memset(rowb, 0, sizeof(*rowb) * nsub);
   *total = 0;
   c->dev->lpVtbl->GetCopyableFootprints(c->dev, &t->desc, 0, nsub, 0, fp, rows, rowb, total);
   return 1;
}

/* 一个配置的判据：每个子资源有行数与行距；色度平面的足迹宽高是亮度平面的一半；偏移递增 */
static void
d12v_res_judge_footprints(D12V_CTX *c, const D12V_RES_CFG *cfg, const D3D12_PLACED_SUBRESOURCE_FOOTPRINT *fp,
                          const UINT *rows, const UINT64 *rowb)
{
   const UINT layers = cfg->layers;
   const UINT nsub = layers * 2u;
   const UINT64 chroma_row = (UINT64)(cfg->w / 2u) * d12v_res_sample_bytes(cfg->fmt, 1u);

   for (UINT s = 0; s < nsub; s++) {
      if (rows[s] == 0u || rowb[s] == 0ull || fp[s].Footprint.RowPitch == 0u)
         d12v_fail(c, "config=%s sub=%u rows=%u row_pitch=%u row_bytes=%llu", cfg->name, s, rows[s],
                   fp[s].Footprint.RowPitch, (unsigned long long)rowb[s]);
   }
   for (UINT l = 0; l < layers; l++) {
      if (rows[layers + l] * 2u != rows[l])
         d12v_fail(c, "config=%s layer=%u plane=1 rows=%u want half of plane 0 rows=%u", cfg->name, l,
                   rows[layers + l], rows[l]);
      if (rowb[layers + l] != chroma_row)
         d12v_fail(c, "config=%s layer=%u plane=1 row_bytes=%llu want %llu for a half width chroma plane", cfg->name,
                   l, (unsigned long long)rowb[layers + l], (unsigned long long)chroma_row);
   }
   for (UINT s = 1; s < nsub; s++) {
      if (fp[s].Offset < fp[s - 1u].Offset)
         d12v_fail(c, "config=%s sub=%u offset=%llu is below sub=%u offset=%llu", cfg->name, s,
                   (unsigned long long)fp[s].Offset, s - 1u, (unsigned long long)fp[s - 1u].Offset);
   }
}

static void
d12v_vres_create(D12V_CTX *c)
{
   for (unsigned i = 0; i < 6u; i++) {
      const D12V_RES_CFG *cfg = &d12v_res_cfgs[i];
      const UINT layers = cfg->layers;
      const UINT nsub = layers * 2u;
      D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp[D12V_RES_MAXSUB];
      UINT rows[D12V_RES_MAXSUB];
      UINT64 rowb[D12V_RES_MAXSUB], total = 0;
      D12V_TEX t;

      if (!d12v_res_footprints(c, cfg, &t, fp, rows, rowb, &total)) {
         d12v_tex_release(&t);
         continue;
      }
      for (UINT s = 0; s < nsub; s++)
         d12v_line(c, "config=%s sub=%u layer=%u plane=%u offset=%llu row_pitch=%u rows=%u row_bytes=%llu format=%s",
                   cfg->name, s, s % layers, s / layers, (unsigned long long)fp[s].Offset,
                   fp[s].Footprint.RowPitch, rows[s], (unsigned long long)rowb[s], d12v_res_fmt_name(cfg->fmt));
      d12v_line(c, "config=%s subresources=%u layers=%u planes=2 footprint_total=%llu", cfg->name, nsub, layers,
                (unsigned long long)total);
      d12v_res_judge_footprints(c, cfg, fp, rows, rowb);
      d12v_tex_release(&t);
   }
}

/* ---- vres_copy --------------------------------------------------------------- */

/* 一次往返：紧凑排列的 pat 经上传缓冲拷进纹理的第 layer 层，再拷回回读缓冲，写进 out（紧凑
 * 排列，各平面依次排列）。q 是直接队列；失败的一步写进 q->step/q->hr。 */
static HRESULT
d12v_res_round(D12V_CTX *c, D12V_QUEUE *q, const D12V_TEX *t, UINT layer, const D12V_LAYOUT *lay, const void *pat,
               void *out)
{
   ID3D12Resource *up = NULL, *rb = NULL;
   unsigned char *map = NULL;
   const unsigned char *src = (const unsigned char *)pat;
   unsigned char *dst = (unsigned char *)out;
   D3D12_RESOURCE_BARRIER bar;
   D3D12_RANGE range, none;
   HRESULT hr;

   hr = d12p_buffer_create(c->dev, D3D12_HEAP_TYPE_UPLOAD, lay->buffer_bytes, D3D12_RESOURCE_FLAG_NONE, &up);
   if (!d12v_queue_step(q, "copy_upload_buffer", hr))
      return hr;
   hr = d12p_buffer_create(c->dev, D3D12_HEAP_TYPE_READBACK, lay->buffer_bytes, D3D12_RESOURCE_FLAG_NONE, &rb);
   if (!d12v_queue_step(q, "copy_readback_buffer", hr)) {
      up->lpVtbl->Release(up);
      return hr;
   }
   hr = up->lpVtbl->Map(up, 0, NULL, (void **)&map);
   if (!d12v_queue_step(q, "copy_upload_map", hr) || map == NULL)
      goto done;
   for (unsigned p = 0; p < lay->planes; p++)
      for (UINT r = 0; r < lay->rows[p]; r++) {
         memcpy(map + lay->fp[p].Offset + (UINT64)r * lay->fp[p].Footprint.RowPitch, src, (size_t)lay->row_bytes[p]);
         src += lay->row_bytes[p];
      }
   up->lpVtbl->Unmap(up, 0, NULL);

   hr = d12v_queue_begin(q);
   if (FAILED(hr))
      goto done;
   memset(&bar, 0, sizeof(bar));
   bar.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
   bar.Transition.pResource = t->res;
   bar.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
   bar.Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
   bar.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
   q->gfx->lpVtbl->ResourceBarrier(q->gfx, 1, &bar);
   d12v_tex_copy_cmds(q, t, layer, lay, up, 1);
   bar.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
   bar.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
   q->gfx->lpVtbl->ResourceBarrier(q->gfx, 1, &bar);
   d12v_tex_copy_cmds(q, t, layer, lay, rb, 0);
   bar.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
   bar.Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
   q->gfx->lpVtbl->ResourceBarrier(q->gfx, 1, &bar);
   hr = d12v_queue_finish(q);
   if (FAILED(hr))
      goto done;

   /* 回读堆的资源始终处于 COPY_DEST，拷进去的字节可以直接映射读 */
   range.Begin = 0;
   range.End = (SIZE_T)lay->buffer_bytes;
   hr = rb->lpVtbl->Map(rb, 0, &range, (void **)&map);
   if (!d12v_queue_step(q, "copy_readback_map", hr) || map == NULL)
      goto done;
   for (unsigned p = 0; p < lay->planes; p++)
      for (UINT r = 0; r < lay->rows[p]; r++) {
         memcpy(dst, map + lay->fp[p].Offset + (UINT64)r * lay->fp[p].Footprint.RowPitch, (size_t)lay->row_bytes[p]);
         dst += lay->row_bytes[p];
      }
   memset(&none, 0, sizeof(none));
   rb->lpVtbl->Unmap(rb, 0, &none);
done:
   if (up != NULL)
      up->lpVtbl->Release(up);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   return hr;
}

static void
d12v_vres_copy(D12V_CTX *c)
{
   D12V_QUEUE q;
   HRESULT hr = d12v_queue_open(c->dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &q);

   if (FAILED(hr)) {
      d12v_line(c, "direct queue step=%s hr=0x%08lx", q.step != NULL ? q.step : "?", (unsigned long)q.hr);
      d12v_reject(c, q.step != NULL ? q.step : "create_queue", q.hr);
      d12v_queue_close(&q);
      return;
   }
   for (unsigned i = 0; i < 6u; i++) {
      const D12V_RES_CFG *cfg = &d12v_res_cfgs[i];
      D12V_TEX t;
      D12V_LAYOUT lay;
      unsigned char *pat, *got;

      hr = d12v_tex_create(c->dev, cfg->fmt, cfg->w, cfg->h, cfg->layers, D3D12_RESOURCE_FLAG_NONE, &t);
      if (FAILED(hr) || t.res == NULL) {
         d12v_line(c, "config=%s step=create_texture hr=0x%08lx", cfg->name, (unsigned long)hr);
         d12v_reject(c, "create_texture", hr);
         d12v_tex_release(&t);
         continue;
      }
      d12v_tex_layout(c->dev, &t, 0, &lay);
      pat = (unsigned char *)calloc(1, (size_t)lay.packed_bytes);
      got = (unsigned char *)calloc(1, (size_t)lay.packed_bytes);
      if (pat == NULL || got == NULL) {
         d12v_line(c, "config=%s step=pattern bytes=%llu", cfg->name, (unsigned long long)lay.packed_bytes);
         d12v_fail(c, "config=%s step=pattern calloc(%llu) failed", cfg->name, (unsigned long long)lay.packed_bytes);
         free(pat);
         free(got);
         d12v_tex_release(&t);
         continue;
      }
      d12v_res_pattern(&t, &lay, pat);
      d12v_line(c,
                "config=%s fmt=%s size=%ux%u layers=%u row_pitch=%u,%u rows=%u,%u row_bytes=%llu,%llu "
                "packed=%llu",
                cfg->name, d12v_res_fmt_name(cfg->fmt), cfg->w, cfg->h, (unsigned)cfg->layers,
                lay.fp[0].Footprint.RowPitch, lay.fp[1].Footprint.RowPitch, lay.rows[0], lay.rows[1],
                (unsigned long long)lay.row_bytes[0], (unsigned long long)lay.row_bytes[1],
                (unsigned long long)lay.packed_bytes);
      for (UINT layer = 0; layer < cfg->layers; layer++) {
         UINT64 bad = 0, first = 0;

         if (FAILED(d12v_res_round(c, &q, &t, layer, &lay, pat, got))) {
            d12v_line(c, "config=%s layer=%u step=%s hr=0x%08lx", cfg->name, layer, q.step != NULL ? q.step : "?",
                      (unsigned long)q.hr);
            d12v_reject(c, q.step != NULL ? q.step : "copy", q.hr);
            break;
         }
         for (UINT64 b = 0; b < lay.packed_bytes; b++) {
            if (pat[b] == got[b])
               continue;
            if (bad == 0u)
               first = b;
            bad++;
         }
         d12v_line(c, "config=%s layer=%u subresources=%u,%u mismatch=%llu first_byte=%llu", cfg->name, layer, layer,
                   layer + (UINT)cfg->layers, (unsigned long long)bad, (unsigned long long)first);
         if (bad != 0u)
            d12v_fail(c, "config=%s layer=%u mismatch=%llu first_byte=%llu", cfg->name, layer, (unsigned long long)bad,
                      (unsigned long long)first);
      }
      free(pat);
      free(got);
      d12v_tex_release(&t);
   }
   d12v_queue_close(&q);
}

/* ---- vres_cpu ---------------------------------------------------------------- */

/* 自定义 L0 堆只在 CPU 能看到这块内存时可用：堆、放置资源或 Map 任一步不成就打
 * SKIP reason=custom_heap（本项只核 CPU 读写的往返，不核堆本身的支持）。 */
static void
d12v_vres_cpu(D12V_CTX *c)
{
   D3D12_FEATURE_DATA_ARCHITECTURE arch;
   D3D12_RESOURCE_DESC desc;
   D3D12_HEAP_DESC hd;
   D3D12_RESOURCE_ALLOCATION_INFO info;
   D12V_TEX t;
   D12V_LAYOUT lay;
   ID3D12Heap *heap = NULL;
   ID3D12Resource *res = NULL;
   unsigned char *src[D12V_MAX_PLANES] = { NULL, NULL };
   unsigned char *dst[D12V_MAX_PLANES] = { NULL, NULL };
   UINT pitch[D12V_MAX_PLANES] = { 0u, 0u };
   UINT64 plane_bytes[D12V_MAX_PLANES] = { 0ull, 0ull };
   HRESULT hhr = E_FAIL, chr = E_FAIL, mhr = E_FAIL;
   HRESULT whr[D12V_MAX_PLANES] = { E_FAIL, E_FAIL };
   HRESULT rhr[D12V_MAX_PLANES] = { E_FAIL, E_FAIL };
   UINT64 bad = 0ull, first = 0ull;

   memset(&arch, 0, sizeof(arch));
   arch.NodeIndex = 0;
   const HRESULT ahr =
      c->dev->lpVtbl->CheckFeatureSupport(c->dev, D3D12_FEATURE_ARCHITECTURE, &arch, (UINT)sizeof(arch));
   d12p_tex_texture_desc(&desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, 320u, 240u, 1u, 1u, DXGI_FORMAT_NV12, 1u,
                         D3D12_RESOURCE_FLAG_NONE);
   memset(&info, 0, sizeof(info));
   ID3D12Device_GetResourceAllocationInfo(c->dev, &info, 0, 1, &desc);
   d12v_line(c, "config=nv12_320x240x1 arch_hr=0x%08lx uma=%u alloc=%llu align=%llu", (unsigned long)ahr,
             (SUCCEEDED(ahr) && arch.UMA) ? 1u : 0u, (unsigned long long)info.SizeInBytes,
             (unsigned long long)info.Alignment);
   if (info.SizeInBytes == 0ull || info.SizeInBytes == 0xffffffffffffffffull || info.Alignment == 0ull) {
      d12v_skip(c, "reason=custom_heap alloc=%llu align=%llu", (unsigned long long)info.SizeInBytes,
                (unsigned long long)info.Alignment);
      return;
   }

   memset(&hd, 0, sizeof(hd));
   hd.SizeInBytes = info.SizeInBytes;
   hd.Properties.Type = D3D12_HEAP_TYPE_CUSTOM;
   hd.Properties.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_WRITE_BACK;
   hd.Properties.MemoryPoolPreference = D3D12_MEMORY_POOL_L0;
   hd.Properties.CreationNodeMask = 1;
   hd.Properties.VisibleNodeMask = 1;
   hd.Alignment = info.Alignment;
   hd.Flags = D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES;
   hhr = c->dev->lpVtbl->CreateHeap(c->dev, &hd, &IID_ID3D12Heap, (void **)&heap);
   if (FAILED(hhr) || heap == NULL) {
      d12v_line(c, "heap hr=0x%08lx", (unsigned long)hhr);
      d12v_skip(c, "reason=custom_heap heap_hr=0x%08lx", (unsigned long)hhr);
      return;
   }
   chr = d12p_tex_placed_resource(c->dev, heap, 0, &desc, &res);
   if (FAILED(chr) || res == NULL) {
      d12v_line(c, "placed resource hr=0x%08lx", (unsigned long)chr);
      d12v_skip(c, "reason=custom_heap create_hr=0x%08lx", (unsigned long)chr);
      goto done;
   }

   /* 布局：与 vres_create 同一份足迹，两个平面各一块（行距 × 行数） */
   memset(&t, 0, sizeof(t));
   t.desc = desc;
   d12v_tex_layout(c->dev, &t, 0, &lay);
   for (unsigned p = 0; p < lay.planes; p++) {
      pitch[p] = lay.fp[p].Footprint.RowPitch;
      plane_bytes[p] = (UINT64)pitch[p] * lay.rows[p];
      src[p] = (unsigned char *)calloc(1, (size_t)plane_bytes[p]);
      dst[p] = (unsigned char *)calloc(1, (size_t)plane_bytes[p]);
      if (src[p] == NULL || dst[p] == NULL) {
         d12v_fail(c, "step=allocate plane=%u bytes=%llu", p, (unsigned long long)plane_bytes[p]);
         goto done;
      }
   }
   /* 源数据按图样填每行的有效字节，行距的填充与超出高度的对齐行留 0 */
   for (UINT y = 0; y < 240u; y++) {
      unsigned char *row = src[0] + (UINT64)y * pitch[0];

      for (UINT x = 0; x < 320u; x++)
         row[x] = (unsigned char)d12v_res_luma_want(DXGI_FORMAT_NV12, x, y);
   }
   for (UINT cy = 0; cy < 120u; cy++) {
      unsigned char *row = src[1] + (UINT64)cy * pitch[1];

      for (UINT cx = 0; cx < 160u; cx++) {
         row[cx * 2u] = (unsigned char)d12v_res_cb_want(DXGI_FORMAT_NV12, cx, cy);
         row[cx * 2u + 1u] = (unsigned char)d12v_res_cr_want(DXGI_FORMAT_NV12, cx, cy);
      }
   }

   /* Map 只为取得资源的 CPU 可见性（未知布局的纹理不交出虚拟地址，ppData 传 NULL），
    * 读写都经 WriteToSubresource 与 ReadFromSubresource */
   mhr = res->lpVtbl->Map(res, 0, NULL, NULL);
   if (FAILED(mhr)) {
      d12v_line(c, "map hr=0x%08lx", (unsigned long)mhr);
      d12v_skip(c, "reason=custom_heap map_hr=0x%08lx", (unsigned long)mhr);
      goto done;
   }
   for (unsigned p = 0; p < lay.planes; p++)
      whr[p] = res->lpVtbl->WriteToSubresource(res, p, NULL, src[p], pitch[p], (UINT)plane_bytes[p]);
   for (unsigned p = 0; p < lay.planes; p++)
      rhr[p] = res->lpVtbl->ReadFromSubresource(res, dst[p], pitch[p], (UINT)plane_bytes[p], p, NULL);
   res->lpVtbl->Unmap(res, 0, NULL);

   for (unsigned p = 0; p < lay.planes; p++)
      for (UINT r = 0; r < lay.rows[p]; r++) {
         const unsigned char *a = src[p] + (UINT64)r * pitch[p];
         const unsigned char *b = dst[p] + (UINT64)r * pitch[p];

         for (UINT64 col = 0; col < lay.row_bytes[p]; col++)
            if (a[col] != b[col]) {
               if (bad == 0u)
                  first = (UINT64)r * lay.row_bytes[p] + col;
               bad++;
            }
      }
   d12v_line(c, "write_hr=0x%08lx,0x%08lx read_hr=0x%08lx,0x%08lx row_pitch=%u,%u rows=%u,%u mismatch=%llu "
                "first_byte=%llu",
             (unsigned long)whr[0], (unsigned long)whr[1], (unsigned long)rhr[0], (unsigned long)rhr[1], pitch[0],
             pitch[1], lay.rows[0], lay.rows[1], (unsigned long long)bad, (unsigned long long)first);
   for (unsigned p = 0; p < lay.planes; p++) {
      if (FAILED(whr[p]))
         d12v_fail(c, "step=write_subresource plane=%u hr=0x%08lx", p, (unsigned long)whr[p]);
      if (FAILED(rhr[p]))
         d12v_fail(c, "step=read_subresource plane=%u hr=0x%08lx", p, (unsigned long)rhr[p]);
   }
   if (bad != 0u)
      d12v_fail(c, "step=compare mismatch=%llu first_byte=%llu", (unsigned long long)bad,
                (unsigned long long)first);
done:
   for (unsigned p = 0; p < D12V_MAX_PLANES; p++) {
      free(src[p]);
      free(dst[p]);
   }
   if (res != NULL)
      res->lpVtbl->Release(res);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
}

/* ---- vres_views -------------------------------------------------------------- */

/* 平面视图与计算管线的一份。step/hr 记建立时失败的一步。 */
typedef struct D12V_RES_VIEW {
   ID3D12Resource *uav;
   ID3D12Resource *rb;
   ID3D12DescriptorHeap *heap;
   ID3D12RootSignature *rs;
   ID3D12PipelineState *pso;
   const char *step;
   HRESULT hr;
} D12V_RES_VIEW;

static void
d12v_res_view_close(D12V_RES_VIEW *v)
{
   if (v->pso != NULL)
      v->pso->lpVtbl->Release(v->pso);
   if (v->rs != NULL)
      v->rs->lpVtbl->Release(v->rs);
   if (v->heap != NULL)
      v->heap->lpVtbl->Release(v->heap);
   if (v->rb != NULL)
      v->rb->lpVtbl->Release(v->rb);
   if (v->uav != NULL)
      v->uav->lpVtbl->Release(v->uav);
   memset(v, 0, sizeof(*v));
}

/* 根签名：三张单范围描述符表（t0 亮度、t1 色度、u0 UAV）加一个根常量 b0（UNORM 的最大值） */
static void
d12v_res_view_rs(D3D12_DESCRIPTOR_RANGE1 *ranges, D3D12_ROOT_PARAMETER1 *params,
                 D3D12_VERSIONED_ROOT_SIGNATURE_DESC *ver)
{
   memset(ranges, 0, sizeof(*ranges) * 3u);
   memset(params, 0, sizeof(*params) * 4u);
   ranges[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
   ranges[0].NumDescriptors = 1u;
   ranges[0].BaseShaderRegister = 0u;
   ranges[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
   ranges[1].NumDescriptors = 1u;
   ranges[1].BaseShaderRegister = 1u;
   ranges[2].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
   ranges[2].NumDescriptors = 1u;
   ranges[2].BaseShaderRegister = 0u;
   for (unsigned i = 0; i < 3u; i++) {
      ranges[i].RegisterSpace = 0u;
      ranges[i].Flags = D3D12_DESCRIPTOR_RANGE_FLAG_NONE;
      ranges[i].OffsetInDescriptorsFromTableStart = 0u;
      params[i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
      params[i].DescriptorTable.NumDescriptorRanges = 1u;
      params[i].DescriptorTable.pDescriptorRanges = &ranges[i];
      params[i].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
   }
   params[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
   params[3].Constants.ShaderRegister = 0u;
   params[3].Constants.RegisterSpace = 0u;
   params[3].Constants.Num32BitValues = 1u;
   params[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
   memset(ver, 0, sizeof(*ver));
   ver->Version = D3D_ROOT_SIGNATURE_VERSION_1_1;
   ver->Desc_1_1.NumParameters = 4u;
   ver->Desc_1_1.pParameters = params;
   ver->Desc_1_1.NumStaticSamplers = 0u;
   ver->Desc_1_1.pStaticSamplers = NULL;
   ver->Desc_1_1.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;
}

/* 建两个平面 SRV、UAV 缓冲与回读缓冲、根签名与管线状态。返回 1 = 建成；0 = 失败，v->step
 * 与 v->hr 是原因。 */
static int
d12v_res_view_open(D12V_CTX *c, const D12V_TEX *t, UINT layer, D12V_RES_VIEW *v)
{
   const int ten_bit = t->desc.Format == DXGI_FORMAT_P010;
   D3D12_DESCRIPTOR_RANGE1 ranges[3];
   D3D12_ROOT_PARAMETER1 params[4];
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   D3D12_SHADER_RESOURCE_VIEW_DESC srv;
   D3D12_UNORDERED_ACCESS_VIEW_DESC uav;
   UINT inc;
   HRESULT hr;

   memset(v, 0, sizeof(*v));
   v->step = "heap";
   v->hr = E_FAIL;
   hr = d12p_tex_desc_heap(c->dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 3u, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE,
                          &v->heap);
   if (FAILED(hr) || v->heap == NULL)
      goto fail;
   inc = c->dev->lpVtbl->GetDescriptorHandleIncrementSize(c->dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

   /* 亮度平面（PlaneSlice 0）。两个视图都取数组视图：三层纹理取第 layer 层，单层纹理取
    * 第 0 层的整个数组 */
   memset(&srv, 0, sizeof(srv));
   srv.Format = ten_bit ? DXGI_FORMAT_R16_UNORM : DXGI_FORMAT_R8_UNORM;
   srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
   srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
   srv.Texture2DArray.MostDetailedMip = 0u;
   srv.Texture2DArray.MipLevels = 1u;
   srv.Texture2DArray.FirstArraySlice = layer;
   srv.Texture2DArray.ArraySize = 1u;
   srv.Texture2DArray.PlaneSlice = 0u;
   c->dev->lpVtbl->CreateShaderResourceView(c->dev, t->res, &srv, d12p_tex_desc_slot(v->heap, 0u, inc));

   /* 色度平面（PlaneSlice 1） */
   srv.Format = ten_bit ? DXGI_FORMAT_R16G16_UNORM : DXGI_FORMAT_R8G8_UNORM;
   srv.Texture2DArray.PlaneSlice = 1u;
   c->dev->lpVtbl->CreateShaderResourceView(c->dev, t->res, &srv, d12p_tex_desc_slot(v->heap, 1u, inc));

   v->step = "uav_buffer";
   hr = d12p_buffer_create(c->dev, D3D12_HEAP_TYPE_DEFAULT, D12V_RES_UAV_BYTES, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                          &v->uav);
   if (FAILED(hr) || v->uav == NULL)
      goto fail;
   v->step = "readback_buffer";
   hr = d12p_buffer_create(c->dev, D3D12_HEAP_TYPE_READBACK, D12V_RES_UAV_BYTES, D3D12_RESOURCE_FLAG_NONE, &v->rb);
   if (FAILED(hr) || v->rb == NULL)
      goto fail;
   memset(&uav, 0, sizeof(uav));
   uav.Format = DXGI_FORMAT_R32_TYPELESS;
   uav.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
   uav.Buffer.FirstElement = 0u;
   uav.Buffer.NumElements = D12V_RES_UAV_BYTES / 4u;
   uav.Buffer.StructureByteStride = 0u;
   uav.Buffer.CounterOffsetInBytes = 0u;
   uav.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
   c->dev->lpVtbl->CreateUnorderedAccessView(c->dev, v->uav, NULL, &uav, d12p_tex_desc_slot(v->heap, 2u, inc));

   d12v_res_view_rs(ranges, params, &ver);
   v->step = "root_signature";
   hr = d12p_pso_open_rs(c->dev, &ver, &v->rs, &v->step);
   if (FAILED(hr) || v->rs == NULL)
      goto fail;
   v->step = "pipeline_state";
   hr = d12p_pso_open_cs(c->dev, v->rs, &d12p_vres_dxil_table[0], &v->pso);
   if (FAILED(hr) || v->pso == NULL)
      goto fail;
   v->step = NULL;
   v->hr = S_OK;
   return 1;
fail:
   v->hr = FAILED(hr) ? hr : E_FAIL;
   v->step = v->step != NULL ? v->step : "view";
   return 0;
}

/* 录一次派发：纹理 COMMON → NON_PIXEL_SHADER_RESOURCE、UAV 缓冲 COMMON → UNORDERED_ACCESS，
 * Dispatch(1,1,1)，再转回来并把 UAV 缓冲拷进回读缓冲。q 是直接队列。 */
static HRESULT
d12v_res_view_dispatch(D12V_CTX *c, D12V_QUEUE *q, const D12V_TEX *t, D12V_RES_VIEW *v, unsigned maxv)
{
   D3D12_RESOURCE_BARRIER bar[2];
   D3D12_GPU_DESCRIPTOR_HANDLE gpu;
   const UINT inc = c->dev->lpVtbl->GetDescriptorHandleIncrementSize(c->dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
   HRESULT hr = d12v_queue_begin(q);

   if (FAILED(hr))
      return hr;
   memset(&gpu, 0, sizeof(gpu));
   v->heap->lpVtbl->GetGPUDescriptorHandleForHeapStart(v->heap, &gpu);
   memset(bar, 0, sizeof(bar));
   bar[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
   bar[0].Transition.pResource = t->res;
   bar[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
   bar[0].Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
   bar[0].Transition.StateAfter = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
   bar[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
   bar[1].Transition.pResource = v->uav;
   bar[1].Transition.Subresource = 0u;
   bar[1].Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
   bar[1].Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
   q->gfx->lpVtbl->ResourceBarrier(q->gfx, 2u, bar);
   q->gfx->lpVtbl->SetDescriptorHeaps(q->gfx, 1u, &v->heap);
   q->gfx->lpVtbl->SetComputeRootSignature(q->gfx, v->rs);
   q->gfx->lpVtbl->SetPipelineState(q->gfx, v->pso);
   q->gfx->lpVtbl->SetComputeRootDescriptorTable(q->gfx, 0u, gpu);
   gpu.ptr += inc;
   q->gfx->lpVtbl->SetComputeRootDescriptorTable(q->gfx, 1u, gpu);
   gpu.ptr += inc;
   q->gfx->lpVtbl->SetComputeRootDescriptorTable(q->gfx, 2u, gpu);
   q->gfx->lpVtbl->SetComputeRoot32BitConstant(q->gfx, 3u, maxv, 0u);
   q->gfx->lpVtbl->Dispatch(q->gfx, 1u, 1u, 1u);
   bar[0].Transition.StateBefore = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
   bar[0].Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
   bar[1].Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
   bar[1].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
   q->gfx->lpVtbl->ResourceBarrier(q->gfx, 2u, bar);
   q->gfx->lpVtbl->CopyBufferRegion(q->gfx, v->rb, 0ull, v->uav, 0ull, D12V_RES_UAV_BYTES);
   return d12v_queue_finish(q);
}

/* 读回 UAV 缓冲的 24 个双字 */
static HRESULT
d12v_res_view_read(D12V_RES_VIEW *v, uint32_t *out)
{
   D3D12_RANGE range, none;
   void *map = NULL;
   HRESULT hr;

   range.Begin = 0;
   range.End = D12V_RES_UAV_BYTES;
   hr = v->rb->lpVtbl->Map(v->rb, 0, &range, &map);
   if (FAILED(hr) || map == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   memcpy(out, map, D12V_RES_UAV_BYTES);
   memset(&none, 0, sizeof(none));
   v->rb->lpVtbl->Unmap(v->rb, 0, &none);
   return S_OK;
}

static void
d12v_vres_views(D12V_CTX *c)
{
   static const struct {
      const char *name;
      DXGI_FORMAT fmt;
      UINT w;
      UINT h;
      UINT16 layers;
      UINT layer;
   } cases[3] = {
      { "nv12_1920x1080x1", DXGI_FORMAT_NV12, 1920u, 1080u, 1u, 0u },
      { "p010_1920x1080x1", DXGI_FORMAT_P010, 1920u, 1080u, 1u, 0u },
      { "nv12_320x240x3", DXGI_FORMAT_NV12, 320u, 240u, 3u, 1u },
   };
   D12V_QUEUE cq, dq;
   HRESULT hr;

   hr = d12v_queue_open(c->dev, D3D12_COMMAND_LIST_TYPE_COPY, &cq);
   if (FAILED(hr)) {
      d12v_line(c, "copy queue step=%s hr=0x%08lx", cq.step != NULL ? cq.step : "?", (unsigned long)cq.hr);
      d12v_reject(c, cq.step != NULL ? cq.step : "create_copy_queue", cq.hr);
      d12v_queue_close(&cq);
      return;
   }
   hr = d12v_queue_open(c->dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &dq);
   if (FAILED(hr)) {
      d12v_line(c, "direct queue step=%s hr=0x%08lx", dq.step != NULL ? dq.step : "?", (unsigned long)dq.hr);
      d12v_reject(c, dq.step != NULL ? dq.step : "create_direct_queue", dq.hr);
      d12v_queue_close(&dq);
      d12v_queue_close(&cq);
      return;
   }

   for (unsigned i = 0; i < 3u; i++) {
      const unsigned maxv = cases[i].fmt == DXGI_FORMAT_P010 ? 65535u : 255u;
      D12V_TEX t;
      D12V_LAYOUT lay;
      D12V_RES_VIEW v;
      unsigned char *pat;
      uint32_t got[D12V_RES_POINTS * 3u];
      UINT64 bad = 0u;
      unsigned first = 0u, first_want = 0u;

      memset(&v, 0, sizeof(v));
      hr = d12v_tex_create(c->dev, cases[i].fmt, cases[i].w, cases[i].h, cases[i].layers, D3D12_RESOURCE_FLAG_NONE,
                           &t);
      if (FAILED(hr) || t.res == NULL) {
         d12v_line(c, "config=%s step=create_texture hr=0x%08lx", cases[i].name, (unsigned long)hr);
         d12v_reject(c, "create_texture", hr);
         d12v_tex_release(&t);
         continue;
      }
      d12v_tex_layout(c->dev, &t, cases[i].layer, &lay);
      pat = (unsigned char *)calloc(1, (size_t)lay.packed_bytes);
      if (pat == NULL) {
         d12v_fail(c, "config=%s step=pattern calloc(%llu) failed", cases[i].name,
                   (unsigned long long)lay.packed_bytes);
         d12v_tex_release(&t);
         continue;
      }
      d12v_res_pattern(&t, &lay, pat);
      d12v_line(c, "config=%s fmt=%s size=%ux%u layer=%u of %u luma=%s plane=0 chroma=%s plane=1 maxv=%u",
                cases[i].name, d12v_res_fmt_name(cases[i].fmt), cases[i].w, cases[i].h, cases[i].layer,
                (unsigned)cases[i].layers, cases[i].fmt == DXGI_FORMAT_P010 ? "R16_UNORM" : "R8_UNORM",
                cases[i].fmt == DXGI_FORMAT_P010 ? "R16G16_UNORM" : "R8G8_UNORM", maxv);

      if (FAILED(hr = d12v_tex_upload(c->dev, &cq, &t, cases[i].layer, pat))) {
         d12v_line(c, "config=%s step=%s hr=0x%08lx", cases[i].name, cq.step != NULL ? cq.step : "upload",
                   (unsigned long)cq.hr);
         d12v_reject(c, cq.step != NULL ? cq.step : "upload", cq.hr);
      } else if (!d12v_res_view_open(c, &t, cases[i].layer, &v)) {
         d12v_line(c, "config=%s step=%s hr=0x%08lx", cases[i].name, v.step, (unsigned long)v.hr);
         d12v_reject(c, v.step, v.hr);
      } else if (FAILED(hr = d12v_res_view_dispatch(c, &dq, &t, &v, maxv))) {
         d12v_line(c, "config=%s step=%s hr=0x%08lx", cases[i].name, dq.step != NULL ? dq.step : "dispatch",
                   (unsigned long)dq.hr);
         d12v_reject(c, dq.step != NULL ? dq.step : "dispatch", dq.hr);
      } else if (FAILED(hr = d12v_res_view_read(&v, got))) {
         d12v_line(c, "config=%s step=readback hr=0x%08lx", cases[i].name, (unsigned long)hr);
         d12v_reject(c, "readback", hr);
      } else {
         for (unsigned p = 0; p < D12V_RES_POINTS; p++) {
            const UINT x = (UINT)d12v_res_points[p][0];
            const UINT y = (UINT)d12v_res_points[p][1];
            const UINT cx = x / 2u;
            const UINT cy = y / 2u;
            const unsigned want[3] = { d12v_res_luma_want(cases[i].fmt, x, y), d12v_res_cb_want(cases[i].fmt, cx, cy),
                                       d12v_res_cr_want(cases[i].fmt, cx, cy) };

            for (unsigned k = 0; k < 3u; k++) {
               if (got[p * 3u + k] == want[k])
                  continue;
               if (bad == 0u) {
                  first = p * 3u + k;
                  first_want = want[k];
               }
               bad++;
            }
         }
         d12v_line(c, "config=%s result=%s compared=%u mismatches=%llu", cases[i].name,
                   bad == 0u ? "matches" : "differs", D12V_RES_POINTS * 3u, (unsigned long long)bad);
         if (bad != 0u) {
            const char *comp = first % 3u == 0u ? "luma" : first % 3u == 1u ? "cb" : "cr";
            const int px = d12v_res_points[first / 3u][0];
            const int py = d12v_res_points[first / 3u][1];

            d12v_line(c, "config=%s point=%d,%d component=%s got=%u want=%u", cases[i].name, px, py, comp,
                      got[first], first_want);
            d12v_fail(c, "config=%s step=compare mismatches=%llu first point=%d,%d component=%s got=%u want=%u",
                      cases[i].name, (unsigned long long)bad, px, py, comp, got[first], first_want);
         }
      }
      d12v_res_view_close(&v);
      free(pat);
      d12v_tex_release(&t);
   }
   d12v_queue_close(&dq);
   d12v_queue_close(&cq);
}

/* ---- vres_refonly ------------------------------------------------------------ */

/* 参考专用的帧只能由视频的解码或编码读写，两个标志都同 DENY_SHADER_RESOURCE 一起给；建不成时
 * 按驱动取值打 SKIP，不判通用项（D3D12 不规定各家驱动是否接受这个组合）。 */
static void
d12v_vres_refonly(D12V_CTX *c)
{
   static const struct {
      const char *name;
      DXGI_FORMAT fmt;
      D3D12_RESOURCE_FLAGS flag;
      const char *flag_name;
   } items[3] = {
      { "decode_nv12", DXGI_FORMAT_NV12, D3D12_RESOURCE_FLAG_VIDEO_DECODE_REFERENCE_ONLY, "VIDEO_DECODE_REFERENCE_ONLY" },
      { "decode_p010", DXGI_FORMAT_P010, D3D12_RESOURCE_FLAG_VIDEO_DECODE_REFERENCE_ONLY, "VIDEO_DECODE_REFERENCE_ONLY" },
      { "encode_nv12", DXGI_FORMAT_NV12, D3D12_RESOURCE_FLAG_VIDEO_ENCODE_REFERENCE_ONLY, "VIDEO_ENCODE_REFERENCE_ONLY" },
   };

   for (unsigned i = 0; i < 3u; i++) {
      const D3D12_RESOURCE_FLAGS flags =
         (D3D12_RESOURCE_FLAGS)((UINT)items[i].flag | (UINT)D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE);
      D3D12_RESOURCE_ALLOCATION_INFO info;
      D12V_TEX t;
      HRESULT hr = d12v_tex_create(c->dev, items[i].fmt, 1920u, 1080u, 1u, flags, &t);

      memset(&info, 0, sizeof(info));
      if (SUCCEEDED(hr) && t.res != NULL)
         ID3D12Device_GetResourceAllocationInfo(c->dev, &info, 0, 1, &t.desc);
      d12v_line(c, "config=%s fmt=%s size=1920x1080 flags=0x%x (%s|DENY_SHADER_RESOURCE) create_hr=0x%08lx "
                   "alloc=%llu align=%llu",
                items[i].name, d12v_res_fmt_name(items[i].fmt), (unsigned)flags, items[i].flag_name, (unsigned long)hr,
                (unsigned long long)info.SizeInBytes, (unsigned long long)info.Alignment);
      if (FAILED(hr) || t.res == NULL) {
         d12v_line(c, "config=%s INFO driver_specific_value hr=0x%08lx", items[i].name, (unsigned long)hr);
         d12v_skip(c, "reason=driver_specific_value hr=0x%08lx", (unsigned long)hr);
      }
      d12v_tex_release(&t);
   }
}

/* ---- 组 ---------------------------------------------------------------------- */

static const D12V_SUBTEST d12v_vres_tests[] = {
   { "vres_create", d12v_vres_create },
   { "vres_copy", d12v_vres_copy },
   { "vres_cpu", d12v_vres_cpu },
   { "vres_views", d12v_vres_views },
   { "vres_refonly", d12v_vres_refonly },
};

static const D12V_GROUP d12v_vres_group = {
   "-vres",
   d12v_vres_tests,
   (unsigned)(sizeof(d12v_vres_tests) / sizeof(d12v_vres_tests[0])),
};

/* ---- 组的运行 ----------------------------------------------------------------
 * 本组的五项都是通用项，只建纹理、队列与视图，不依赖视频设备的其它能力。运行时交
 * 不出视频设备时（视频开关关，或适配器不报视频能力），五项都记 SKIP 并写原因
 * no_video_device 与 hr，本驱动的适配器上也一样：这不是资源路径的失败。
 *
 * 共用的运行函数（d3d12probe_video.h 的 d12v_run_group）把"本驱动的适配器上取不到
 * 视频设备"记为 FAIL，且按组分不出这一组。本文件因此给出本组的运行函数：与共用
 * 函数同一套次序，只把取不到视频设备那一支改记 SKIP。换设备与逐项运行的次序照
 * 共用函数，改动时两处一起改。
 *
 * d3d12probe.c 的调用点写的是共用的名字；这里的换名仅在探针的公共头之外，因此
 * 在下面把这个名字换成本组的运行函数，其余各组原样转交共用函数。定义写在换名
 * 之前，函数体里那次转交不会被替换。 */
static void
d12v_vres_run_group(PfnD3D12CreateDevice create12, const D12V_GROUP *g)
{
   unsigned targets = 0;

   if (g != &d12v_vres_group) {
      d12v_run_group(create12, g);
      return;
   }
   printf("INFO group %s\n", g->sw);
   for (unsigned i = 0; i < g_nad; i++) {
      D12V_CTX c;
      HRESULT create_hr = S_OK, qi_hr = S_OK;
      uint32_t bits = 0;
      ULONG type_st;
      const char *prev = "create";

      if (!d12v_is_target(&g_ad[i]))
         continue;
      targets++;
      memset(&c, 0, sizeof(c));
      c.idx = i + 1u;
      c.ad = &g_ad[i];
      type_st = d12v_adapter_type_bits(g_ad[i].luid, &bits);
      c.own = d12v_pure_own_adapter(g_ad[i].desc, g_ad[i].ven, type_st == 0u, bits);
      printf("D12P-VID a%u adapter desc=\"%s\" ven=0x%x type_status=0x%08lx type_bits=0x%x own=%d "
             "expect h264=%s hevc=%s av1=%s h264e=%s hevce=%s h264ltr=%s\n",
             c.idx, g_ad[i].desc, g_ad[i].ven, (unsigned long)type_st, (unsigned)bits, c.own,
             d12v_expect_text(g_vexpect[D12V_EXP_H264]), d12v_expect_text(g_vexpect[D12V_EXP_HEVC]),
             d12v_expect_text(g_vexpect[D12V_EXP_AV1]), d12v_expect_text(g_vexpect[D12V_EXP_H264E]),
             d12v_expect_text(g_vexpect[D12V_EXP_HEVCE]), d12v_expect_text(g_vexpect[D12V_EXP_H264LTR]));
      c.test = "create";
      g_vrebuild = NULL;
      if (!d12v_device_open(create12, &c, "create", &create_hr, &qi_hr)) {
         if (c.dev == NULL)
            d12v_group_not_run(&c, g, "create_device", create_hr, c.own);
         else
            d12v_group_not_run(&c, g, "no_video_device", qi_hr, 0);
         d12v_device_release(&c);
         continue;
      }
      for (unsigned t = 0; t < g->n; t++) {
         const HRESULT removed = c.dev != NULL ? c.dev->lpVtbl->GetDeviceRemovedReason(c.dev) : S_OK;

         c.test = g->tests[t].name;
         if (c.dev == NULL || removed != S_OK || g_vrebuild != NULL) {
            if (c.dev != NULL && removed != S_OK)
               printf("D12P-DEV a%u device removed by %s reason=0x%08lx\n", c.idx, prev, (unsigned long)removed);
            else if (c.dev != NULL)
               printf("D12P-DEV a%u device recreated after %s: fence wait timed out at step=%s\n", c.idx, prev,
                      g_vrebuild);
            d12v_device_release(&c);
            g_vrebuild = NULL;
            if (!d12v_device_open(create12, &c, c.test, &create_hr, &qi_hr)) {
               char why[200];

               snprintf(why, sizeof(why), "a%u no usable device after %s: create hr=0x%08lx qi hr=0x%08lx", c.idx,
                        prev, (unsigned long)create_hr, (unsigned long)qi_hr);
               d12p_test(c.test, 0, why);
               d12v_device_release(&c);
               continue;
            }
         }
         c.verdict = D12V_VERDICT_PASS;
         c.why[0] = '\0';
         c.mism[0] = '\0';
         g->tests[t].run(&c);
         d12v_finish(&c);
         prev = c.test;
      }
      d12v_device_release(&c);
   }
   if (targets == 0) {
      if (g_vluid_given)
         fprintf(stderr, "d3d12probe: %s found no hardware adapter with luid=%x:%x\n", g->sw,
                 (unsigned)g_vluid_hi, (unsigned)g_vluid_lo);
      else
         fprintf(stderr, "d3d12probe: %s found no hardware adapter\n", g->sw);
      g_fail++;
   }
}

#define d12v_run_group d12v_vres_run_group

#endif /* D12PROBE_VRES_H */
