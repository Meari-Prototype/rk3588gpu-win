/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_x12.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-TEST-PGFX
 *
 * d3d12probe 的 -x12 组（文档 docs\d3d12\testing\probe-graphics\）。
 *
 * 本文件由 d3d12probe.c 在 d3d12probe_draw.h 之后包含一次，不单独编译。用那里的判定
 * （d12p_test）、渲染目标与回读（D12P_DRAW_TARGET 的建法、d12p_draw_read 的逐像素比对
 * 规则）、命令列表（d12p_draw_pass_create）、上传缓冲与顶点缓冲视图（d12p_draw_upload、
 * d12p_draw_vbv）、执行与等待（d12p_cmd_execute_wait）、图形着色器的查表
 * （d12p_gfx_find）、三种缺省状态（d12p_gfx_default_*）、带输入汇编标志的根签名
 * （d12p_gfx_fill_ia_rs）与图形组共用的运行器（d12p_gfx_run_group）。本组自己的十份
 * 着色器在 d3d12probe_x12_dxil.h。
 *
 * 本组覆盖三块能力，全部离屏、64×64、读回逐像素比对，不建窗口、不在屏幕上画任何内容：
 *   - 显式渲染通道（ID3D12GraphicsCommandList4 的 BeginRenderPass/EndRenderPass）：
 *     rpass_clear、rpass_clear_draw、rpass_preserve、rpass_discard、rpass_ds、
 *     rpass_resolve、rpass_resolve_rect、rpass_suspend 八项；
 *   - 三个动态状态（OMSetFrontAndBackStencilRef、RSSetDepthBias、
 *     IASetIndexBufferStripCutValue）与 Bundle 带出：opt_stencil_fb、opt_depth_bias、
 *     opt_strip_cut、opt_bundle 四项；
 *   - 视图实例化（D3D12_VIEW_INSTANCING_DESC）：vinst_two、vinst_vp、vinst_mask、
 *     vinst_query、vinst_sysval0 五项，以及带几何段、带外壳与域段、两个视图同在一层
 *     的 vinst_gs、vinst_tess、vinst_samelayer 三项（本驱动按逐视图循环绘制的三类）。
 * 组的第一行打印设备回答的六项能力，对应项不支持或缺少所需接口时该项打一行
 * TEST <测试名> SKIP a<序号> reason=<能力名>，不计入 RESULT 的 pass 与 fail。
 * 每一项都给出结果：不运行的打一行 SKIP；其余路径恰好打一行 TEST 的 PASS 或 FAIL，
 * 建对象失败也判 FAIL，原因写出对象与返回值（各项末尾的收尾判定 d12p_x12_finish）。
 * 子测试返回时一行判定都没有（提前返回），运行器打 TEST <测试名> FAIL reason=no_result
 * 并计入 fail（d12p_gfx_run_group_checked）。电脑上 rpass_discard 在 WARP 上跳过，不带
 * -warp 时进程崩在它上面，见那一份函数开头的说明。
 *
 * 明细行的前缀是组名加 D12P-（见下面）：stage=caps（能力）、stage=setup（建对象）、stage=run
 * （关闭、执行与等待）、stage=read（某个目标的逐像素比对）、stage=compare（两个目标
 * 的逐像素比对）、stage=ds（深度与模板平面的比对）。
 */
#ifndef D12PROBE_X12_H
#define D12PROBE_X12_H

#include "d3d12probe_x12_dxil.h"

/* 明细行的前缀 */
#define D12P_X12_TAG "D12P-X12"

/* 期待值用的颜色（R8G8B8A8_UNORM 的字节）：黑（清除色）、常量颜色像素着色器
 * gfx_color_ps 的输出（0.25、0.5、0.75、1）、视图 0 与视图 1 的颜色（x12_vinst_ps
 * 的输出 0.25、0、0、1 与 0、0.5、0、1）。 */
static const unsigned char d12p_x12_black[4] = { 0, 0, 0, 255 };
static const unsigned char d12p_x12_color[4] = { 64, 128, 191, 255 };
static const unsigned char d12p_x12_vi0[4] = { 64, 0, 0, 255 };
static const unsigned char d12p_x12_vi1[4] = { 0, 128, 0, 255 };
static const unsigned char d12p_x12_clear_half[4] = { 64, 128, 191, 255 }; /* 全幅清除色 */
static const unsigned char d12p_x12_red[4] = { 255, 0, 0, 255 };
static const float d12p_x12_black_f[4] = { 0.0f, 0.0f, 0.0f, 1.0f };

/* ---- 着色器容器 ------------------------------------------------------------ */

static const struct d12p_pso_dxil *
d12p_x12_find(const char *name)
{
   for (unsigned i = 0; i < d12p_x12_dxil_count; i++) {
      if (strcmp(d12p_x12_dxil_table[i].name, name) == 0)
         return &d12p_x12_dxil_table[i];
   }
   return NULL;
}

/* ---- 设备回答的能力 --------------------------------------------------------
 * 显式渲染通道的层级与 RenderPassesValid、视图实例化的层级、三个动态状态的支持位。
 * 每一项的查询失败按不支持处理（原因写 hr）。
 *
 * 渲染通道的层级只写进能力行，不作运行的前提：层级 0 表示驱动没有实现通道的 DDI 表，
 * 运行时把应用的 BeginRenderPass 换算成设渲染目标与普通清除，应用的调用照样成立
 * （规范的 Checking for Support 一节：先确认 RenderPassesValid 为真，层级只说明驱动
 * 利用了多少）。应用侧的通道能不能用由 RenderPassesValid 决定，显式通道的各项以它为
 * 前提；层级 0 时读回走的是运行时的换算加驱动的普通绘制路径。 */

typedef struct D12P_X12_CAPS {
   HRESULT opt3_hr, opt5_hr, opt14_hr, opt15_hr, opt16_hr, opt18_hr, opt2_hr;
   unsigned view_instancing_tier;
   unsigned render_pass_tier;
   unsigned render_passes_valid;
   unsigned stencil_ref_mask;
   unsigned dynamic_strip_cut;
   unsigned dynamic_depth_bias;
   unsigned sample_positions_tier;
} D12P_X12_CAPS;

static D12P_X12_CAPS g_x12_caps;

static int
d12p_x12_gate(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   D3D12_FEATURE_DATA_D3D12_OPTIONS3 o3;
   D3D12_FEATURE_DATA_D3D12_OPTIONS5 o5;
   D3D12_FEATURE_DATA_D3D12_OPTIONS14 o14;
   D3D12_FEATURE_DATA_D3D12_OPTIONS15 o15;
   D3D12_FEATURE_DATA_D3D12_OPTIONS16 o16;
   D3D12_FEATURE_DATA_D3D12_OPTIONS18 o18;
   D3D12_FEATURE_DATA_D3D12_OPTIONS2 o2;

   (void)ctx;
   memset(&g_x12_caps, 0, sizeof(g_x12_caps));
   memset(&o3, 0, sizeof(o3));
   memset(&o5, 0, sizeof(o5));
   memset(&o14, 0, sizeof(o14));
   memset(&o15, 0, sizeof(o15));
   memset(&o16, 0, sizeof(o16));
   memset(&o18, 0, sizeof(o18));
   memset(&o2, 0, sizeof(o2));
   g_x12_caps.opt3_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS3, &o3, (UINT)sizeof(o3));
   g_x12_caps.opt5_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS5, &o5, (UINT)sizeof(o5));
   g_x12_caps.opt14_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS14, &o14, (UINT)sizeof(o14));
   g_x12_caps.opt15_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS15, &o15, (UINT)sizeof(o15));
   g_x12_caps.opt16_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS16, &o16, (UINT)sizeof(o16));
   g_x12_caps.opt18_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS18, &o18, (UINT)sizeof(o18));
   g_x12_caps.opt2_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS2, &o2, (UINT)sizeof(o2));
   if (SUCCEEDED(g_x12_caps.opt3_hr))
      g_x12_caps.view_instancing_tier = (unsigned)o3.ViewInstancingTier;
   if (SUCCEEDED(g_x12_caps.opt5_hr))
      g_x12_caps.render_pass_tier = (unsigned)o5.RenderPassesTier;
   if (SUCCEEDED(g_x12_caps.opt18_hr))
      g_x12_caps.render_passes_valid = o18.RenderPassesValid ? 1u : 0u;
   if (SUCCEEDED(g_x12_caps.opt14_hr))
      g_x12_caps.stencil_ref_mask = o14.IndependentFrontAndBackStencilRefMaskSupported ? 1u : 0u;
   if (SUCCEEDED(g_x12_caps.opt15_hr))
      g_x12_caps.dynamic_strip_cut = o15.DynamicIndexBufferStripCutSupported ? 1u : 0u;
   if (SUCCEEDED(g_x12_caps.opt16_hr))
      g_x12_caps.dynamic_depth_bias = o16.DynamicDepthBiasSupported ? 1u : 0u;
   if (SUCCEEDED(g_x12_caps.opt2_hr))
      g_x12_caps.sample_positions_tier = (unsigned)o2.ProgrammableSamplePositionsTier;

   printf(D12P_X12_TAG " a%u test=caps opt3_hr=0x%08lx view_instancing_tier=%u opt5_hr=0x%08lx render_pass_tier=%u "
          "opt14_hr=0x%08lx stencil_ref_mask=%u opt15_hr=0x%08lx dynamic_strip_cut=%u opt16_hr=0x%08lx "
          "dynamic_depth_bias=%u opt18_hr=0x%08lx render_passes_valid=%u sample_positions_tier=%u\n",
          idx, (unsigned long)g_x12_caps.opt3_hr, g_x12_caps.view_instancing_tier,
          (unsigned long)g_x12_caps.opt5_hr, g_x12_caps.render_pass_tier,
          (unsigned long)g_x12_caps.opt14_hr, g_x12_caps.stencil_ref_mask,
          (unsigned long)g_x12_caps.opt15_hr, g_x12_caps.dynamic_strip_cut,
          (unsigned long)g_x12_caps.opt16_hr, g_x12_caps.dynamic_depth_bias,
          (unsigned long)g_x12_caps.opt18_hr, g_x12_caps.render_passes_valid,
          g_x12_caps.sample_positions_tier);
   return 1;
}

/* 一项不运行：打一行 SKIP 与原因，不判定、不计数。本组的 SKIP 行都经这里打：运行器
 * （d12p_gfx_run_group_checked）靠它分得清"跳过"与"没有结果"。 */
static void
d12p_x12_skip(unsigned idx, const char *test, const char *reason)
{
   d12p_test_skip(test, idx, reason);
}

/* 收尾判定：本项还没有打过判定行（TEST 或 SKIP）时按 ok 判定并计入 RESULT，why 是失败
 * 的原因；中途经 d12p_x12_skip 打过 SKIP 行的不再判。每一项的建对象分支与运行分支都汇到
 * 这里，一条非 SKIP 的路径恰好打一行 TEST：建目标、建列表、建管线状态失败也判 FAIL，
 * 原因写出对象与返回值。 */
static void
d12p_x12_finish(const char *test, int ok, const char *why)
{
   if (!g_test_reported)
      d12p_test(test, ok, why);
}

/* ---- 期待颜色的回调 -------------------------------------------------------- */

/* 一次比对用的两组颜色：x 小于 32 用左半的颜色，否则用右半的颜色 */
static const unsigned char *g_x12_left_color;
static const unsigned char *g_x12_right_color;

static int
d12p_x12_want_lr(unsigned x, unsigned y, unsigned char rgba[4])
{
   (void)y;
   memcpy(rgba, x < D12P_DRAW_SIZE / 2u ? g_x12_left_color : g_x12_right_color, 4);
   return 1;
}

/* 整张一种颜色（用于 rpass_clear） */
static const unsigned char *g_x12_all_color;

static int
d12p_x12_want_all(unsigned x, unsigned y, unsigned char rgba[4])
{
   (void)x;
   (void)y;
   memcpy(rgba, g_x12_all_color, 4);
   return 1;
}

/* opt_strip_cut：左上四分之一（列与行都在 0～31）与右下角的 16×16（48～63）着色，
 * 其余是清除色。矩形边界是整像素，全部像素都判。 */
static int
d12p_x12_want_cut(unsigned x, unsigned y, unsigned char rgba[4])
{
   const int inside = (x < D12P_DRAW_SIZE / 2u && y < D12P_DRAW_SIZE / 2u) || (x >= 48u && y >= 48u);

   memcpy(rgba, inside ? d12p_x12_color : d12p_x12_black, 4);
   return 1;
}

/* 不判像素（rpass_discard 的内容未定义，只核执行完成与设备未移除） */
static int
d12p_x12_want_none(unsigned x, unsigned y, unsigned char rgba[4])
{
   (void)x;
   (void)y;
   (void)rgba;
   return 0;
}

/* ---- 渲染目标 --------------------------------------------------------------
 * 64×64 的二维纹理，层数 1 或 2；可带 RTV 或 DSV、可带按子资源分段的回读缓冲。
 * 视图实例化要多层，渲染通道的解析要一张多采样的纹理（不带回读）。颜色目标一个
 * 层就是一个子资源，拷贝数等于层数；带模板的深度目标另有模板平面，拷贝数由
 * d12p_x12_ds_readback_create 给成 2。 */

#define D12P_X12_MAX_LAYERS 2u
#define D12P_X12_VIEW_NONE 0u
#define D12P_X12_VIEW_RTV 1u
#define D12P_X12_VIEW_DSV 2u

typedef struct D12P_X12_TARGET {
   ID3D12Resource *tex;
   ID3D12DescriptorHeap *view_heap; /* RTV 或 DSV 堆；不需要视图时为空 */
   D3D12_CPU_DESCRIPTOR_HANDLE view;
   ID3D12Resource *rb; /* 回读缓冲；不读回时为空 */
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp[D12P_X12_MAX_LAYERS];
   UINT rows[D12P_X12_MAX_LAYERS];
   UINT layers;
   UINT copy_count; /* 回读缓冲里的子资源份数：颜色目标是层数，深度目标另加模板平面 */
   UINT64 total;
   DXGI_FORMAT format;
} D12P_X12_TARGET;

static HRESULT
d12p_x12_target_create(ID3D12Device *dev, DXGI_FORMAT format, UINT layers, UINT samples,
                       D3D12_RESOURCE_FLAGS flags, unsigned view_kind, int want_rb, D12P_X12_TARGET *t,
                       const char **stage)
{
   D3D12_RESOURCE_DESC desc;
   HRESULT hr;

   memset(t, 0, sizeof(*t));
   if (layers == 0 || layers > D12P_X12_MAX_LAYERS)
      return E_INVALIDARG;
   t->layers = layers;
   t->copy_count = layers;
   t->format = format;
   *stage = "tex";
   d12p_tex_texture_desc(&desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, D12P_DRAW_SIZE, D12P_DRAW_SIZE,
                         (UINT16)layers, 1, format, samples, flags);
   hr = d12p_tex_committed(dev, &desc, &t->tex);
   if (FAILED(hr) || t->tex == NULL)
      return FAILED(hr) ? hr : E_FAIL;

   if (want_rb) {
      *stage = "footprint";
      dev->lpVtbl->GetCopyableFootprints(dev, &desc, 0, layers, 0, t->fp, t->rows, NULL, &t->total);
      if (t->total == 0 || t->rows[0] == 0)
         return E_FAIL;
      *stage = "readback";
      hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, t->total, D3D12_RESOURCE_FLAG_NONE, &t->rb);
      if (FAILED(hr) || t->rb == NULL)
         return FAILED(hr) ? hr : E_FAIL;
   }

   if (view_kind == D12P_X12_VIEW_NONE) {
      *stage = "ok";
      return S_OK;
   }
   *stage = "view_heap";
   hr = d12p_tex_desc_heap(dev, view_kind == D12P_X12_VIEW_RTV ? D3D12_DESCRIPTOR_HEAP_TYPE_RTV
                                                               : D3D12_DESCRIPTOR_HEAP_TYPE_DSV,
                           1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, &t->view_heap);
   if (FAILED(hr) || t->view_heap == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   {
      const UINT inc = dev->lpVtbl->GetDescriptorHandleIncrementSize(
         dev, view_kind == D12P_X12_VIEW_RTV ? D3D12_DESCRIPTOR_HEAP_TYPE_RTV
                                             : D3D12_DESCRIPTOR_HEAP_TYPE_DSV);

      t->view = d12p_tex_desc_slot(t->view_heap, 0, inc);
   }
   /* 描述为空：RTV 取资源格式与全部层（多层是 TEXTURE2D_ARRAY 视图），DSV 同。 */
   if (view_kind == D12P_X12_VIEW_RTV)
      dev->lpVtbl->CreateRenderTargetView(dev, t->tex, NULL, t->view);
   else
      dev->lpVtbl->CreateDepthStencilView(dev, t->tex, NULL, t->view);
   *stage = "ok";
   return S_OK;
}

/* 带模板的深度目标的回读缓冲。这种格式有两个子资源（子资源 = mip + 层 × MipLevels
 * + 平面 × MipLevels × 层数）：0 是深度平面、1 是模板平面，各取一份拷贝足迹。
 * 深度平面按 D24_UNORM_S8_UINT 的 4 字节纹素拷出，模板平面按运行时为模板平面
 * 给出的足迹拷出（每纹素 1 字节）。两份足迹与总量由一次 GetCopyableFootprints
 * 连取，total 已包含两份。 */
static HRESULT
d12p_x12_ds_readback_create(ID3D12Device *dev, D12P_X12_TARGET *t, const char **stage)
{
   D3D12_RESOURCE_DESC desc;
   HRESULT hr;

   if (t->tex == NULL)
      return E_INVALIDARG;
   t->tex->lpVtbl->GetDesc(t->tex, &desc);
   *stage = "ds_footprint";
   dev->lpVtbl->GetCopyableFootprints(dev, &desc, 0, 2, 0, t->fp, t->rows, NULL, &t->total);
   if (t->total == 0 || t->rows[0] == 0 || t->rows[1] == 0 || t->fp[1].Footprint.RowPitch == 0)
      return E_FAIL;
   t->copy_count = 2;
   *stage = "ds_readback";
   hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, t->total, D3D12_RESOURCE_FLAG_NONE, &t->rb);
   if (FAILED(hr) || t->rb == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   *stage = "ok";
   return S_OK;
}

static void
d12p_x12_target_destroy(D12P_X12_TARGET *t)
{
   if (t->rb != NULL)
      t->rb->lpVtbl->Release(t->rb);
   if (t->view_heap != NULL)
      t->view_heap->lpVtbl->Release(t->view_heap);
   if (t->tex != NULL)
      t->tex->lpVtbl->Release(t->tex);
   memset(t, 0, sizeof(*t));
}

/* 把目标转到 COPY_SOURCE，再逐个拷子资源进回读缓冲；颜色目标是逐层，深度目标是
 * 深度平面与模板平面各一份。before 是纹理当前的状态。 */
static void
d12p_x12_copy(ID3D12GraphicsCommandList *cl, const D12P_X12_TARGET *t, D3D12_RESOURCE_STATES before)
{
   d12p_compute_transition(cl, t->tex, before, D3D12_RESOURCE_STATE_COPY_SOURCE);
   for (unsigned i = 0; i < t->copy_count && t->rb != NULL; i++) {
      D3D12_TEXTURE_COPY_LOCATION dst, src;

      memset(&dst, 0, sizeof(dst));
      dst.pResource = t->rb;
      dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
      dst.PlacedFootprint = t->fp[i];
      memset(&src, 0, sizeof(src));
      src.pResource = t->tex;
      src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
      src.SubresourceIndex = i;
      cl->lpVtbl->CopyTextureRegion(cl, &dst, 0, 0, 0, &src, NULL);
   }
}

/* 映射回读缓冲的一层，按 want 逐像素比对，每通道容差 1。 */
static HRESULT
d12p_x12_read(const D12P_X12_TARGET *t, unsigned layer, D12P_DRAW_WANT want, unsigned *judged,
              unsigned *mismatch)
{
   D3D12_RANGE all;
   void *p = NULL;
   HRESULT hr;

   *judged = 0;
   *mismatch = 0;
   if (t->rb == NULL || layer >= t->layers)
      return E_INVALIDARG;
   all.Begin = 0;
   all.End = (SIZE_T)t->total;
   hr = t->rb->lpVtbl->Map(t->rb, 0, &all, &p);
   if (FAILED(hr) || p == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   for (unsigned y = 0; y < D12P_DRAW_SIZE; y++) {
      for (unsigned x = 0; x < D12P_DRAW_SIZE; x++) {
         unsigned char exp[4];
         const unsigned char *got = (const unsigned char *)p + (SIZE_T)t->fp[layer].Offset +
                                    (SIZE_T)y * t->fp[layer].Footprint.RowPitch + (SIZE_T)x * D12P_DRAW_BPP;

         if (!want(x, y, exp))
            continue;
         (*judged)++;
         for (unsigned c = 0; c < D12P_DRAW_BPP; c++) {
            const int d = (int)got[c] - (int)exp[c];

            if (d > 1 || d < -1) {
               (*mismatch)++;
               break;
            }
         }
      }
   }
   t->rb->lpVtbl->Unmap(t->rb, 0, NULL);
   return S_OK;
}

/* 两个目标的同一块矩形逐像素比对（每通道容差 1）；moved 数出 A 与黑色不同的像素。 */
static HRESULT
d12p_x12_compare(const D12P_X12_TARGET *a, unsigned la, const D12P_X12_TARGET *b, unsigned lb, unsigned x0,
                 unsigned y0, unsigned x1, unsigned y1, unsigned *judged, unsigned *diff, unsigned *moved)
{
   D3D12_RANGE all;
   void *pa = NULL, *pb = NULL;
   HRESULT hr;

   *judged = 0;
   *diff = 0;
   *moved = 0;
   all.Begin = 0;
   all.End = (SIZE_T)(a->total > b->total ? a->total : b->total);
   hr = a->rb->lpVtbl->Map(a->rb, 0, &all, &pa);
   if (FAILED(hr) || pa == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   hr = b->rb->lpVtbl->Map(b->rb, 0, &all, &pb);
   if (FAILED(hr) || pb == NULL) {
      a->rb->lpVtbl->Unmap(a->rb, 0, NULL);
      return FAILED(hr) ? hr : E_FAIL;
   }
   for (unsigned y = y0; y < y1 && y < D12P_DRAW_SIZE; y++) {
      for (unsigned x = x0; x < x1 && x < D12P_DRAW_SIZE; x++) {
         const unsigned char *got_a = (const unsigned char *)pa + (SIZE_T)a->fp[la].Offset +
                                      (SIZE_T)y * a->fp[la].Footprint.RowPitch + (SIZE_T)x * D12P_DRAW_BPP;
         const unsigned char *got_b = (const unsigned char *)pb + (SIZE_T)b->fp[lb].Offset +
                                      (SIZE_T)y * b->fp[lb].Footprint.RowPitch + (SIZE_T)x * D12P_DRAW_BPP;
         int bad = 0;

         (*judged)++;
         for (unsigned c = 0; c < D12P_DRAW_BPP; c++) {
            const int d = (int)got_a[c] - (int)got_b[c];

            if (d > 1 || d < -1)
               bad = 1;
         }
         if (bad)
            (*diff)++;
         if (memcmp(got_a, d12p_x12_black, 4) != 0)
            (*moved)++;
      }
   }
   a->rb->lpVtbl->Unmap(a->rb, 0, NULL);
   b->rb->lpVtbl->Unmap(b->rb, 0, NULL);
   return S_OK;
}

/* 数出某一层与黑色不同的像素（rpass_resolve 用来判"确实画了东西"）。 */
static HRESULT
d12p_x12_count_moved(const D12P_X12_TARGET *t, unsigned layer, unsigned x0, unsigned y0, unsigned x1,
                     unsigned y1, unsigned *moved)
{
   D3D12_RANGE all;
   void *p = NULL;
   HRESULT hr;

   *moved = 0;
   all.Begin = 0;
   all.End = (SIZE_T)t->total;
   hr = t->rb->lpVtbl->Map(t->rb, 0, &all, &p);
   if (FAILED(hr) || p == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   for (unsigned y = y0; y < y1 && y < D12P_DRAW_SIZE; y++) {
      for (unsigned x = x0; x < x1 && x < D12P_DRAW_SIZE; x++) {
         const unsigned char *got = (const unsigned char *)p + (SIZE_T)t->fp[layer].Offset +
                                    (SIZE_T)y * t->fp[layer].Footprint.RowPitch + (SIZE_T)x * D12P_DRAW_BPP;

         if (memcmp(got, d12p_x12_black, 4) != 0)
            (*moved)++;
      }
   }
   t->rb->lpVtbl->Unmap(t->rb, 0, NULL);
   return S_OK;
}

/* 读 D24_UNORM_S8_UINT 的深度与模板两个平面。depth 与 stencil 各 64×64。深度取自
 * 子资源 0 的 4 字节纹素的低 24 位，模板取自子资源 1 的每纹素 1 字节。 */
static HRESULT
d12p_x12_read_ds(const D12P_X12_TARGET *t, float *depth, unsigned char *stencil)
{
   D3D12_RANGE all;
   void *p = NULL;
   HRESULT hr;

   all.Begin = 0;
   all.End = (SIZE_T)t->total;
   hr = t->rb->lpVtbl->Map(t->rb, 0, &all, &p);
   if (FAILED(hr) || p == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   for (unsigned y = 0; y < D12P_DRAW_SIZE; y++) {
      const unsigned char *drow = (const unsigned char *)p + (SIZE_T)t->fp[0].Offset +
                                  (SIZE_T)y * t->fp[0].Footprint.RowPitch;
      const unsigned char *srow = (const unsigned char *)p + (SIZE_T)t->fp[1].Offset +
                                  (SIZE_T)y * t->fp[1].Footprint.RowPitch;

      for (unsigned x = 0; x < D12P_DRAW_SIZE; x++) {
         const UINT32 word = *(const UINT32 *)(const void *)(drow + (SIZE_T)x * 4u);

         depth[y * D12P_DRAW_SIZE + x] = (float)(word & 0xffffffu) / 16777215.0f;
         stencil[y * D12P_DRAW_SIZE + x] = srow[x];
      }
   }
   t->rb->lpVtbl->Unmap(t->rb, 0, NULL);
   return S_OK;
}

/* ---- 命令列表与执行 --------------------------------------------------------
 * 在本组自己的结构里保管同一份直接列表的三个接口：4（显式通道与解析）、8（正反面
 * 模板参考值）、9（深度偏移与条带切断）。取不到的接口留空，用它的项打 SKIP。 */

typedef struct D12P_X12_PASS {
   D12P_DRAW_PASS base;
   ID3D12GraphicsCommandList1 *list1;
   ID3D12GraphicsCommandList4 *list4;
   ID3D12GraphicsCommandList8 *list8;
   ID3D12GraphicsCommandList9 *list9;
} D12P_X12_PASS;

/* 从一张已建的直接列表取四个接口。 */
static void
d12p_x12_pass_qi(D12P_X12_PASS *p)
{
   p->base.list->lpVtbl->QueryInterface(p->base.list, &IID_ID3D12GraphicsCommandList1, (void **)&p->list1);
   p->base.list->lpVtbl->QueryInterface(p->base.list, &IID_ID3D12GraphicsCommandList4, (void **)&p->list4);
   p->base.list->lpVtbl->QueryInterface(p->base.list, &IID_ID3D12GraphicsCommandList8, (void **)&p->list8);
   p->base.list->lpVtbl->QueryInterface(p->base.list, &IID_ID3D12GraphicsCommandList9, (void **)&p->list9);
}

static HRESULT
d12p_x12_pass_create(ID3D12Device *dev, D12P_X12_PASS *p)
{
   HRESULT hr;

   memset(p, 0, sizeof(*p));
   hr = d12p_draw_pass_create(dev, &p->base);
   if (FAILED(hr))
      return hr;
   d12p_x12_pass_qi(p);
   return S_OK;
}

/* 一张额外的直接列表（挂起与恢复要用两张列表，参考画面用第三张），共用同一队列。 */
static HRESULT
d12p_x12_list_create(ID3D12Device *dev, ID3D12CommandAllocator **alloc, ID3D12GraphicsCommandList **list,
                     ID3D12GraphicsCommandList4 **list4)
{
   HRESULT hr;

   *alloc = NULL;
   *list = NULL;
   *list4 = NULL;
   hr = dev->lpVtbl->CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &IID_ID3D12CommandAllocator,
                                            (void **)alloc);
   if (FAILED(hr) || *alloc == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   hr = dev->lpVtbl->CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, *alloc, NULL,
                                       &IID_ID3D12GraphicsCommandList, (void **)list);
   if (FAILED(hr) || *list == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   hr = (*list)->lpVtbl->QueryInterface(*list, &IID_ID3D12GraphicsCommandList4, (void **)list4);
   return hr;
}

static void
d12p_x12_pass_destroy(D12P_X12_PASS *p)
{
   if (p->list9 != NULL)
      p->list9->lpVtbl->Release(p->list9);
   if (p->list8 != NULL)
      p->list8->lpVtbl->Release(p->list8);
   if (p->list4 != NULL)
      p->list4->lpVtbl->Release(p->list4);
   if (p->list1 != NULL)
      p->list1->lpVtbl->Release(p->list1);
   d12p_draw_pass_destroy(&p->base);
}

/* 关闭、执行、等待，打印运行行；返回 1 = 关闭、执行与等待都成功且设备未移除。 */
static int
d12p_x12_run(unsigned idx, const char *test, ID3D12Device *dev, D12P_X12_PASS *p, char *why, size_t whysz)
{
   D12P_CMD_RUN exec;
   const HRESULT close_hr = p->base.list->lpVtbl->Close(p->base.list);
   HRESULT removed;

   memset(&exec, 0, sizeof(exec));
   exec.wait = WAIT_FAILED;
   d12p_cmd_execute_wait(dev, p->base.queue, p->base.list, &exec);
   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   printf(D12P_X12_TAG " a%u test=%s stage=run close_hr=0x%08lx fence_hr=0x%08lx wait=%lu removed=0x%08lx\n", idx, test,
          (unsigned long)close_hr, (unsigned long)exec.fence_hr, (unsigned long)exec.wait, (unsigned long)removed);
   if (FAILED(close_hr)) {
      snprintf(why, whysz, "close_hr=0x%08lx", (unsigned long)close_hr);
      return 0;
   }
   if (exec.wait != WAIT_OBJECT_0) {
      d12p_cmd_stage_why(why, whysz, "run", &exec);
      return 0;
   }
   if (removed != S_OK) {
      snprintf(why, whysz, "device removed=0x%08lx", (unsigned long)removed);
      return 0;
   }
   return 1;
}

/* 同一次提交里执行多张列表（挂起与恢复：A、B 与参考画面 C 一起交上去）。 */
static int
d12p_x12_run_lists(unsigned idx, const char *test, ID3D12Device *dev, ID3D12CommandQueue *q,
                   ID3D12GraphicsCommandList **lists, unsigned n, char *why, size_t whysz)
{
   D12P_CMD_RUN exec;
   ID3D12CommandList *up[3];
   HRESULT close_hr = S_OK;
   HRESULT removed;

   for (unsigned i = 0; i < n; i++) {
      const HRESULT hr = lists[i]->lpVtbl->Close(lists[i]);

      if (FAILED(hr) && SUCCEEDED(close_hr))
         close_hr = hr;
      up[i] = (ID3D12CommandList *)lists[i];
   }
   memset(&exec, 0, sizeof(exec));
   exec.fence_hr = E_FAIL;
   exec.signal_hr = E_FAIL;
   exec.set_hr = E_FAIL;
   exec.wait = WAIT_FAILED;
   if (SUCCEEDED(close_hr)) {
      HRESULT hr = dev->lpVtbl->CreateFence(dev, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&exec.fence);
      HANDLE ev = NULL;

      exec.fence_hr = hr;
      if (SUCCEEDED(hr) && exec.fence != NULL) {
         ev = CreateEventW(NULL, FALSE, FALSE, NULL);
         if (ev != NULL) {
            q->lpVtbl->ExecuteCommandLists(q, n, up);
            exec.signal_hr = q->lpVtbl->Signal(q, exec.fence, 1);
            exec.set_hr = exec.fence->lpVtbl->SetEventOnCompletion(exec.fence, 1, ev);
         }
      }
      exec.event = ev;
   }
   d12p_cmd_run_wait(&exec);
   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   printf(D12P_X12_TAG " a%u test=%s stage=run close_hr=0x%08lx fence_hr=0x%08lx wait=%lu removed=0x%08lx lists=%u\n",
          idx, test, (unsigned long)close_hr, (unsigned long)exec.fence_hr, (unsigned long)exec.wait,
          (unsigned long)removed, n);
   if (FAILED(close_hr)) {
      snprintf(why, whysz, "close_hr=0x%08lx", (unsigned long)close_hr);
      return 0;
   }
   if (exec.wait != WAIT_OBJECT_0) {
      d12p_cmd_stage_why(why, whysz, "run", &exec);
      return 0;
   }
   if (removed != S_OK) {
      snprintf(why, whysz, "device removed=0x%08lx", (unsigned long)removed);
      return 0;
   }
   return 1;
}

/* 读一层并按 want 比对，打印读回行；返回 1 = 读回成功且不符数为 0。 */
static int
d12p_x12_judge(unsigned idx, const char *test, const D12P_X12_TARGET *t, unsigned layer, D12P_DRAW_WANT want,
               char *why, size_t whysz)
{
   unsigned judged = 0, mismatch = 0;
   const HRESULT hr = d12p_x12_read(t, layer, want, &judged, &mismatch);

   printf(D12P_X12_TAG " a%u test=%s stage=read layer=%u read_hr=0x%08lx judged=%u mismatch=%u\n", idx, test, layer,
          (unsigned long)hr, judged, mismatch);
   if (FAILED(hr)) {
      snprintf(why, whysz, "layer=%u read_hr=0x%08lx", layer, (unsigned long)hr);
      return 0;
   }
   if (mismatch != 0) {
      snprintf(why, whysz, "layer=%u judged=%u mismatch=%u", layer, judged, mismatch);
      return 0;
   }
   return 1;
}

/* ---- 显式渲染通道 ---------------------------------------------------------- */

/* 一个渲染目标、深度模板（可空）与两个结束访问的构造。 */
static D3D12_RENDER_PASS_BEGINNING_ACCESS
d12p_x12_begin_access(D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE type, DXGI_FORMAT format, const float clear[4])
{
   D3D12_RENDER_PASS_BEGINNING_ACCESS a;

   memset(&a, 0, sizeof(a));
   a.Type = type;
   if (type == D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_CLEAR) {
      a.Clear.ClearValue.Format = format;
      memcpy(a.Clear.ClearValue.Color, clear, sizeof(float) * 4);
   }
   return a;
}

static D3D12_RENDER_PASS_ENDING_ACCESS
d12p_x12_end_access(D3D12_RENDER_PASS_ENDING_ACCESS_TYPE type)
{
   D3D12_RENDER_PASS_ENDING_ACCESS a;

   memset(&a, 0, sizeof(a));
   a.Type = type;
   return a;
}

/* 渲染通道各项的共同前提：RenderPassesValid、列表 4。返回 0 时已打 SKIP 行。
 * 层级不是前提（原因见"设备回答的能力"）：层级 0 时各项照常运行，判的是运行时换算
 * 之后驱动的普通路径，与层级 1 时驱动的显式通道读回应当相同。 */
static int
d12p_x12_rpass_ready(unsigned idx, const char *test, const D12P_X12_PASS *p)
{
   if (!g_x12_caps.render_passes_valid) {
      d12p_x12_skip(idx, test, "render_passes_valid");
      return 0;
   }
   if (p->list4 == NULL) {
      d12p_x12_skip(idx, test, "no_render_pass_list");
      return 0;
   }
   return 1;
}

/* 左半的四边形（六个顶点，x -1～0、y -1～1）与右半的同形四边形；z 由调用方给。 */
static void
d12p_x12_quad(float (*v)[5], unsigned at, float x0, float y0, float x1, float y1, float z)
{
   static const float corner[6][2] = {
      { 0.0f, 1.0f }, { 1.0f, 1.0f }, { 0.0f, 0.0f }, { 1.0f, 1.0f }, { 1.0f, 0.0f }, { 0.0f, 0.0f },
   };

   for (unsigned i = 0; i < 6; i++) {
      v[at + i][0] = x0 + (x1 - x0) * corner[i][0];
      v[at + i][1] = y0 + (y1 - y0) * corner[i][1];
      v[at + i][2] = z;
      v[at + i][3] = 0.0f;
      v[at + i][4] = 0.0f;
   }
}

/* 与 d12p_x12_quad 同一块矩形，但顶点次序相反：屏幕坐标里是逆时针，作背面。 */
static void
d12p_x12_quad_back(float (*v)[5], unsigned at, float x0, float y0, float x1, float y1, float z)
{
   static const float corner[6][2] = {
      { 1.0f, 1.0f }, { 0.0f, 1.0f }, { 1.0f, 0.0f }, { 0.0f, 1.0f }, { 0.0f, 0.0f }, { 1.0f, 0.0f },
   };

   for (unsigned i = 0; i < 6; i++) {
      v[at + i][0] = x0 + (x1 - x0) * corner[i][0];
      v[at + i][1] = y0 + (y1 - y0) * corner[i][1];
      v[at + i][2] = z;
      v[at + i][3] = 0.0f;
      v[at + i][4] = 0.0f;
   }
}

/* 一个渲染目标 CLEAR、结束 PRESERVE，通道里不画：全幅是清除色。 */
static void
d12p_x12_rpass_clear(unsigned idx, ID3D12Device *dev)
{
   static const float clear[4] = { 0.25f, 0.5f, 0.75f, 1.0f };
   D12P_X12_TARGET t;
   D12P_X12_PASS pass;
   D3D12_RENDER_PASS_RENDER_TARGET_DESC rt;
   const char *stage = "";
   char why[192] = "";
   HRESULT th, ph;
   int ok = 1;

   th = d12p_x12_target_create(dev, DXGI_FORMAT_R8G8B8A8_UNORM, 1, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                               D12P_X12_VIEW_RTV, 1, &t, &stage);
   ph = d12p_x12_pass_create(dev, &pass);
   printf(D12P_X12_TAG " a%u test=rpass_clear stage=setup target_hr=0x%08lx pass_hr=0x%08lx target_stage=%s row_pitch=%u "
          "total=%llu\n",
          idx, (unsigned long)th, (unsigned long)ph, stage, t.fp[0].Footprint.RowPitch,
          (unsigned long long)t.total);
   if (FAILED(th)) {
      ok = 0;
      snprintf(why, sizeof(why), "target stage=%s hr=0x%08lx", stage, (unsigned long)th);
   } else if (FAILED(ph)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_hr=0x%08lx", (unsigned long)ph);
   } else if (d12p_x12_rpass_ready(idx, "rpass_clear", &pass)) {
      ID3D12GraphicsCommandList *cl = pass.base.list;

      d12p_compute_transition(cl, t.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
      memset(&rt, 0, sizeof(rt));
      rt.cpuDescriptor = t.view;
      rt.BeginningAccess = d12p_x12_begin_access(D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_CLEAR,
                                                 DXGI_FORMAT_R8G8B8A8_UNORM, clear);
      rt.EndingAccess = d12p_x12_end_access(D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_PRESERVE);
      pass.list4->lpVtbl->BeginRenderPass(pass.list4, 1, &rt, NULL, D3D12_RENDER_PASS_FLAG_NONE);
      pass.list4->lpVtbl->EndRenderPass(pass.list4);
      d12p_x12_copy(cl, &t, D3D12_RESOURCE_STATE_RENDER_TARGET);
      ok = d12p_x12_run(idx, "rpass_clear", dev, &pass, why, sizeof(why));
      g_x12_all_color = d12p_x12_clear_half;
      if (ok)
         ok = d12p_x12_judge(idx, "rpass_clear", &t, 0, d12p_x12_want_all, why, sizeof(why));
   }

   d12p_x12_finish("rpass_clear", ok, ok ? "" : why);
   d12p_x12_pass_destroy(&pass);
   d12p_x12_target_destroy(&t);
}

/* CLEAR 后画左半四边形：左半是四边形色、右半是清除色（黑）。 */
static void
d12p_x12_rpass_clear_draw(unsigned idx, ID3D12Device *dev)
{
   static const float clear[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
   static const D3D12_INPUT_ELEMENT_DESC elems[2] = {
      { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
   };
   const D3D12_INPUT_LAYOUT_DESC layout = { elems, 2 };
   const struct d12p_pso_dxil *vs = d12p_gfx_find("gfx_input_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_color_ps");
   float verts[6][5];
   D12P_X12_TARGET t;
   D12P_X12_PASS pass;
   D3D12_RENDER_PASS_RENDER_TARGET_DESC rt;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12Resource *vb = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   const char *stage = "";
   char why[192] = "";
   D3D12_VERTEX_BUFFER_VIEW vbv;
   HRESULT th, ph, vb_hr = E_FAIL, rs_hr = E_FAIL, pso_hr = E_FAIL;
   int ok = 1;

   d12p_x12_quad(verts, 0, -1.0f, -1.0f, 0.0f, 1.0f, 0.0f);
   th = d12p_x12_target_create(dev, DXGI_FORMAT_R8G8B8A8_UNORM, 1, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                               D12P_X12_VIEW_RTV, 1, &t, &stage);
   ph = d12p_x12_pass_create(dev, &pass);
   if (d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps))
      vb_hr = d12p_draw_upload(dev, verts, sizeof(verts), &vb);
   if (SUCCEEDED(vb_hr)) {
      d12p_gfx_fill_ia_rs(&ver);
      stage = "rs";
      rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
      if (SUCCEEDED(rs_hr) && rs != NULL) {
         pso_hr = d12p_draw_pso_create(dev, rs, vs, ps, D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
                                       D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED, &layout, NULL, NULL,
                                       DXGI_FORMAT_UNKNOWN, &pso);
         if (SUCCEEDED(pso_hr) && pso == NULL)
            pso_hr = E_FAIL;
      }
   }
   printf(D12P_X12_TAG " a%u test=rpass_clear_draw stage=setup target_hr=0x%08lx pass_hr=0x%08lx vb_hr=0x%08lx "
          "rs_hr=0x%08lx pso_hr=0x%08lx row_pitch=%u total=%llu\n",
          idx, (unsigned long)th, (unsigned long)ph, (unsigned long)vb_hr, (unsigned long)rs_hr,
          (unsigned long)pso_hr, t.fp[0].Footprint.RowPitch, (unsigned long long)t.total);
   if (FAILED(th)) {
      ok = 0;
      snprintf(why, sizeof(why), "target hr=0x%08lx", (unsigned long)th);
   } else if (FAILED(ph)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_hr=0x%08lx", (unsigned long)ph);
   } else if (FAILED(vb_hr) || FAILED(rs_hr) || FAILED(pso_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "vb_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx", (unsigned long)vb_hr,
               (unsigned long)rs_hr, (unsigned long)pso_hr);
   } else if (d12p_x12_rpass_ready(idx, "rpass_clear_draw", &pass)) {
      ID3D12GraphicsCommandList *cl = pass.base.list;

      vbv = d12p_draw_vbv(vb, (UINT)sizeof(verts), 20);
      d12p_compute_transition(cl, t.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
      cl->lpVtbl->SetGraphicsRootSignature(cl, rs);
      cl->lpVtbl->SetPipelineState(cl, pso);
      d12p_draw_viewport(cl, 0.0f, 0.0f, (float)D12P_DRAW_SIZE, (float)D12P_DRAW_SIZE);
      d12p_draw_scissor(cl, 0, 0, (LONG)D12P_DRAW_SIZE, (LONG)D12P_DRAW_SIZE);
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, &vbv);
      memset(&rt, 0, sizeof(rt));
      rt.cpuDescriptor = t.view;
      rt.BeginningAccess = d12p_x12_begin_access(D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_CLEAR,
                                                 DXGI_FORMAT_R8G8B8A8_UNORM, clear);
      rt.EndingAccess = d12p_x12_end_access(D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_PRESERVE);
      pass.list4->lpVtbl->BeginRenderPass(pass.list4, 1, &rt, NULL, D3D12_RENDER_PASS_FLAG_NONE);
      cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);
      pass.list4->lpVtbl->EndRenderPass(pass.list4);
      d12p_x12_copy(cl, &t, D3D12_RESOURCE_STATE_RENDER_TARGET);
      ok = d12p_x12_run(idx, "rpass_clear_draw", dev, &pass, why, sizeof(why));
      g_x12_left_color = d12p_x12_color;
      g_x12_right_color = d12p_x12_black;
      if (ok)
         ok = d12p_x12_judge(idx, "rpass_clear_draw", &t, 0, d12p_x12_want_lr, why, sizeof(why));
   }

   d12p_x12_finish("rpass_clear_draw", ok, ok ? "" : why);
   d12p_x12_pass_destroy(&pass);
   d12p_x12_target_destroy(&t);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
}

/* 先 ClearRenderTargetView 填红，通道 PRESERVE 画左半：左半四边形色、右半红。 */
static void
d12p_x12_rpass_preserve(unsigned idx, ID3D12Device *dev)
{
   static const float red[4] = { 1.0f, 0.0f, 0.0f, 1.0f };
   static const D3D12_INPUT_ELEMENT_DESC elems[2] = {
      { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
   };
   const D3D12_INPUT_LAYOUT_DESC layout = { elems, 2 };
   const struct d12p_pso_dxil *vs = d12p_gfx_find("gfx_input_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_color_ps");
   float verts[6][5];
   D12P_X12_TARGET t;
   D12P_X12_PASS pass;
   D3D12_RENDER_PASS_RENDER_TARGET_DESC rt;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12Resource *vb = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   const char *stage = "";
   char why[192] = "";
   HRESULT th, ph, vb_hr = E_FAIL, rs_hr = E_FAIL, pso_hr = E_FAIL;
   int ok = 1;

   d12p_x12_quad(verts, 0, -1.0f, -1.0f, 0.0f, 1.0f, 0.0f);
   th = d12p_x12_target_create(dev, DXGI_FORMAT_R8G8B8A8_UNORM, 1, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                               D12P_X12_VIEW_RTV, 1, &t, &stage);
   ph = d12p_x12_pass_create(dev, &pass);
   if (d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps))
      vb_hr = d12p_draw_upload(dev, verts, sizeof(verts), &vb);
   if (SUCCEEDED(vb_hr)) {
      d12p_gfx_fill_ia_rs(&ver);
      stage = "rs";
      rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
      if (SUCCEEDED(rs_hr) && rs != NULL) {
         pso_hr = d12p_draw_pso_create(dev, rs, vs, ps, D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
                                       D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED, &layout, NULL, NULL,
                                       DXGI_FORMAT_UNKNOWN, &pso);
         if (SUCCEEDED(pso_hr) && pso == NULL)
            pso_hr = E_FAIL;
      }
   }
   printf(D12P_X12_TAG " a%u test=rpass_preserve stage=setup target_hr=0x%08lx pass_hr=0x%08lx vb_hr=0x%08lx "
          "rs_hr=0x%08lx pso_hr=0x%08lx row_pitch=%u total=%llu\n",
          idx, (unsigned long)th, (unsigned long)ph, (unsigned long)vb_hr, (unsigned long)rs_hr,
          (unsigned long)pso_hr, t.fp[0].Footprint.RowPitch, (unsigned long long)t.total);
   if (FAILED(th)) {
      ok = 0;
      snprintf(why, sizeof(why), "target hr=0x%08lx", (unsigned long)th);
   } else if (FAILED(ph)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_hr=0x%08lx", (unsigned long)ph);
   } else if (FAILED(vb_hr) || FAILED(rs_hr) || FAILED(pso_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "vb_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx", (unsigned long)vb_hr,
               (unsigned long)rs_hr, (unsigned long)pso_hr);
   } else if (d12p_x12_rpass_ready(idx, "rpass_preserve", &pass)) {
      ID3D12GraphicsCommandList *cl = pass.base.list;
      const D3D12_VERTEX_BUFFER_VIEW vbv = d12p_draw_vbv(vb, (UINT)sizeof(verts), 20);

      d12p_compute_transition(cl, t.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
      /* 通道里不许清除，填充在开通道之前做 */
      cl->lpVtbl->ClearRenderTargetView(cl, t.view, red, 0, NULL);
      cl->lpVtbl->SetGraphicsRootSignature(cl, rs);
      cl->lpVtbl->SetPipelineState(cl, pso);
      d12p_draw_viewport(cl, 0.0f, 0.0f, (float)D12P_DRAW_SIZE, (float)D12P_DRAW_SIZE);
      d12p_draw_scissor(cl, 0, 0, (LONG)D12P_DRAW_SIZE, (LONG)D12P_DRAW_SIZE);
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, &vbv);
      memset(&rt, 0, sizeof(rt));
      rt.cpuDescriptor = t.view;
      rt.BeginningAccess = d12p_x12_begin_access(D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_PRESERVE,
                                                 DXGI_FORMAT_R8G8B8A8_UNORM, NULL);
      rt.EndingAccess = d12p_x12_end_access(D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_PRESERVE);
      pass.list4->lpVtbl->BeginRenderPass(pass.list4, 1, &rt, NULL, D3D12_RENDER_PASS_FLAG_NONE);
      cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);
      pass.list4->lpVtbl->EndRenderPass(pass.list4);
      d12p_x12_copy(cl, &t, D3D12_RESOURCE_STATE_RENDER_TARGET);
      ok = d12p_x12_run(idx, "rpass_preserve", dev, &pass, why, sizeof(why));
      g_x12_left_color = d12p_x12_color;
      g_x12_right_color = d12p_x12_red;
      if (ok)
         ok = d12p_x12_judge(idx, "rpass_preserve", &t, 0, d12p_x12_want_lr, why, sizeof(why));
   }

   d12p_x12_finish("rpass_preserve", ok, ok ? "" : why);
   d12p_x12_pass_destroy(&pass);
   d12p_x12_target_destroy(&t);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
}

/* DISCARD 开始，通道里画一个覆盖整张的四边形：像素着色器经 SRV 读这张目标的同一像素，
 * 输出的颜色再与目标混合。像素不判，只核关闭、执行与等待成功、设备未移除。
 *
 * 这一用法 D3D12 不允许，这一项的结果不作为驱动合规与否的依据：
 *   - 目标处于 RENDER_TARGET，这是只写状态；经 SRV 读它之前必须转到
 *     PIXEL_SHADER_RESOURCE 或 NON_PIXEL_SHADER_RESOURCE（SDK 文档讲资源状态的一页）；
 *   - 读写同时进行只许在带 ALLOW_SIMULTANEOUS_ACCESS 的资源上，且写者不得改读者正在
 *     访问的纹素（SDK 文档讲资源标志的一页）；这张纹理只带了 ALLOW_RENDER_TARGET；
 *   - 通道里不许把当前绑定的渲染目标从 RENDER_TARGET 屏障到任何读状态（RenderPasses.md
 *     里讲通道内屏障的一节），应用读不到同一通道里写的内容。
 * 规格对 DISCARD 只要求读它不引起 GPU 挂起，读指 UAV、SRV 一类的绑定读与混合、深度测试
 * 引起的读；并不需要像素着色器采样正在写的目标。
 *
 * 电脑上执行这一绘制时进程崩溃：WARP 崩在 d3d10warp.dll 读空指针，本机的 NVIDIA 适配器
 * 上同样崩；崩溃不违反规格。WARP 上不录这一项、直接打 SKIP，原因名 warp_rt_self_read 写的
 * 是触发条件。跳过只认 WARP：电脑上 -x12 只带 -warp 运行，不带 -warp 时进程崩在第一个
 * 硬件适配器的这一项上，后面的适配器与各项都没有结果。 */
static void
d12p_x12_rpass_discard(unsigned idx, ID3D12Device *dev)
{
   const struct d12p_pso_dxil *vs = d12p_x12_find("x12_quad_vs");
   const struct d12p_pso_dxil *ps = d12p_x12_find("x12_read_ps");
   D12P_X12_TARGET t;
   D12P_X12_PASS pass;
   D3D12_RENDER_PASS_RENDER_TARGET_DESC rt;
   D3D12_DESCRIPTOR_RANGE1 range;
   D3D12_ROOT_PARAMETER1 param;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   D3D12_SHADER_RESOURCE_VIEW_DESC srv;
   D3D12_BLEND_DESC blend;
   ID3D12DescriptorHeap *heap = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   D3D12_GPU_DESCRIPTOR_HANDLE gpu;
   const char *stage = "";
   char why[192] = "";
   HRESULT th, ph, heap_hr = E_FAIL, rs_hr = E_FAIL, pso_hr = E_FAIL;
   int ok = 1;

   /* WARP 上不录，原因见函数开头的说明：这一绘制使 WARP 在 ExecuteCommandLists 里崩溃，
    * 进程退出，打不出任何行、也轮不到后面的各项。 */
   if (g_warp) {
      d12p_x12_skip(idx, "rpass_discard", "warp_rt_self_read");
      return;
   }

   th = d12p_x12_target_create(dev, DXGI_FORMAT_R8G8B8A8_UNORM, 1, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                               D12P_X12_VIEW_RTV, 1, &t, &stage);
   ph = d12p_x12_pass_create(dev, &pass);
   if (d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps)) {
      memset(&range, 0, sizeof(range));
      range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
      range.NumDescriptors = 1;
      range.BaseShaderRegister = 0;
      range.RegisterSpace = 0;
      range.Flags = D3D12_DESCRIPTOR_RANGE_FLAG_NONE;
      memset(&param, 0, sizeof(param));
      param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
      param.DescriptorTable.NumDescriptorRanges = 1;
      param.DescriptorTable.pDescriptorRanges = &range;
      param.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
      memset(&ver, 0, sizeof(ver));
      ver.Version = D3D_ROOT_SIGNATURE_VERSION_1_2;
      ver.Desc_1_2.NumParameters = 1;
      ver.Desc_1_2.pParameters = &param;
      ver.Desc_1_2.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
      stage = "rs";
      rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
      if (SUCCEEDED(rs_hr) && rs != NULL) {
         d12p_gfx_default_blend(&blend);
         blend.RenderTarget[0].BlendEnable = TRUE;
         blend.RenderTarget[0].SrcBlend = D3D12_BLEND_SRC_ALPHA;
         blend.RenderTarget[0].DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
         blend.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
         blend.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ONE;
         blend.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_ZERO;
         blend.RenderTarget[0].BlendOpAlpha = D3D12_BLEND_OP_ADD;
         blend.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
         pso_hr = d12p_draw_pso_create(dev, rs, vs, ps, D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
                                       D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED, NULL, &blend, NULL,
                                       DXGI_FORMAT_UNKNOWN, &pso);
         if (SUCCEEDED(pso_hr) && pso == NULL)
            pso_hr = E_FAIL;
      }
   }
   if (SUCCEEDED(pso_hr)) {
      stage = "heap";
      heap_hr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1,
                                   D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, &heap);
      if (SUCCEEDED(heap_hr) && heap != NULL) {
         const UINT inc =
            dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

         memset(&srv, 0, sizeof(srv));
         srv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
         srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
         srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
         srv.Texture2D.MipLevels = 1;
         dev->lpVtbl->CreateShaderResourceView(dev, t.tex, &srv, d12p_tex_desc_slot(heap, 0, inc));
         memset(&gpu, 0, sizeof(gpu));
         heap->lpVtbl->GetGPUDescriptorHandleForHeapStart(heap, &gpu);
      }
   }
   printf(D12P_X12_TAG " a%u test=rpass_discard stage=setup target_hr=0x%08lx pass_hr=0x%08lx heap_hr=0x%08lx "
          "rs_hr=0x%08lx pso_hr=0x%08lx row_pitch=%u total=%llu\n",
          idx, (unsigned long)th, (unsigned long)ph, (unsigned long)heap_hr, (unsigned long)rs_hr,
          (unsigned long)pso_hr, t.fp[0].Footprint.RowPitch, (unsigned long long)t.total);
   if (FAILED(th)) {
      ok = 0;
      snprintf(why, sizeof(why), "target stage=%s hr=0x%08lx", stage, (unsigned long)th);
   } else if (FAILED(ph)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_hr=0x%08lx", (unsigned long)ph);
   } else if (FAILED(heap_hr) || FAILED(rs_hr) || FAILED(pso_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "heap_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx", (unsigned long)heap_hr,
               (unsigned long)rs_hr, (unsigned long)pso_hr);
   } else if (d12p_x12_rpass_ready(idx, "rpass_discard", &pass)) {
      ID3D12GraphicsCommandList *cl = pass.base.list;

      d12p_compute_transition(cl, t.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
      cl->lpVtbl->SetDescriptorHeaps(cl, 1, &heap);
      cl->lpVtbl->SetGraphicsRootDescriptorTable(cl, 0, gpu);
      cl->lpVtbl->SetGraphicsRootSignature(cl, rs);
      cl->lpVtbl->SetPipelineState(cl, pso);
      d12p_draw_viewport(cl, 0.0f, 0.0f, (float)D12P_DRAW_SIZE, (float)D12P_DRAW_SIZE);
      d12p_draw_scissor(cl, 0, 0, (LONG)D12P_DRAW_SIZE, (LONG)D12P_DRAW_SIZE);
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      memset(&rt, 0, sizeof(rt));
      rt.cpuDescriptor = t.view;
      rt.BeginningAccess = d12p_x12_begin_access(D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_DISCARD,
                                                 DXGI_FORMAT_R8G8B8A8_UNORM, NULL);
      rt.EndingAccess = d12p_x12_end_access(D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_PRESERVE);
      pass.list4->lpVtbl->BeginRenderPass(pass.list4, 1, &rt, NULL, D3D12_RENDER_PASS_FLAG_NONE);
      cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);
      pass.list4->lpVtbl->EndRenderPass(pass.list4);
      d12p_x12_copy(cl, &t, D3D12_RESOURCE_STATE_RENDER_TARGET);
      ok = d12p_x12_run(idx, "rpass_discard", dev, &pass, why, sizeof(why));
      if (ok)
         ok = d12p_x12_judge(idx, "rpass_discard", &t, 0, d12p_x12_want_none, why, sizeof(why));
   }

   d12p_x12_finish("rpass_discard", ok, ok ? "" : why);
   d12p_x12_pass_destroy(&pass);
   d12p_x12_target_destroy(&t);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
}

/* D24_UNORM_S8_UINT：先清深度 1.0、模板 7；通道深度 CLEAR 0.5、模板 NO_ACCESS；LESS
 * 画 z=0.25 的左半与 z=0.75 的右半。判左半着色，深度非绘制处 0.5，模板平面全 7。 */
static void
d12p_x12_rpass_ds(unsigned idx, ID3D12Device *dev)
{
   static const float clear[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
   static const float depth_clear[4] = { 0.5f, 0.0f, 0.0f, 0.0f };
   static const D3D12_INPUT_ELEMENT_DESC elems[2] = {
      { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
   };
   const D3D12_INPUT_LAYOUT_DESC layout = { elems, 2 };
   const struct d12p_pso_dxil *vs = d12p_gfx_find("gfx_input_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_color_ps");
   float verts[12][5];
   float depth[D12P_DRAW_SIZE * D12P_DRAW_SIZE];
   unsigned char stencil[D12P_DRAW_SIZE * D12P_DRAW_SIZE];
   D12P_X12_TARGET t, ds;
   D12P_X12_PASS pass;
   D3D12_RENDER_PASS_RENDER_TARGET_DESC rt;
   D3D12_RENDER_PASS_DEPTH_STENCIL_DESC dsdesc;
   D3D12_DEPTH_STENCIL_DESC dsstate;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12Resource *vb = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   const char *stage = "";
   char why[192] = "";
   HRESULT th, ph, dsh, rbh = E_FAIL, vb_hr = E_FAIL, rs_hr = E_FAIL, pso_hr = E_FAIL, read_hr = E_FAIL;
   unsigned stencil_bad = 0, depth_bad = 0;
   int ok = 1;

   d12p_x12_quad(verts, 0, -1.0f, -1.0f, 0.0f, 1.0f, 0.25f);
   d12p_x12_quad(verts, 6, 0.0f, -1.0f, 1.0f, 1.0f, 0.75f);
   th = d12p_x12_target_create(dev, DXGI_FORMAT_R8G8B8A8_UNORM, 1, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                               D12P_X12_VIEW_RTV, 1, &t, &stage);
   dsh = d12p_x12_target_create(dev, DXGI_FORMAT_D24_UNORM_S8_UINT, 1, 1, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL,
                                D12P_X12_VIEW_DSV, 0, &ds, &stage);
   if (SUCCEEDED(dsh))
      rbh = d12p_x12_ds_readback_create(dev, &ds, &stage);
   ph = d12p_x12_pass_create(dev, &pass);
   if (d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps))
      vb_hr = d12p_draw_upload(dev, verts, sizeof(verts), &vb);
   if (SUCCEEDED(vb_hr)) {
      d12p_gfx_fill_ia_rs(&ver);
      d12p_gfx_default_depth_stencil(&dsstate);
      dsstate.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
      stage = "rs";
      rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
      if (SUCCEEDED(rs_hr) && rs != NULL) {
         pso_hr = d12p_draw_pso_create(dev, rs, vs, ps, D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
                                       D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED, &layout, NULL, &dsstate,
                                       DXGI_FORMAT_D24_UNORM_S8_UINT, &pso);
         if (SUCCEEDED(pso_hr) && pso == NULL)
            pso_hr = E_FAIL;
      }
   }
   printf(D12P_X12_TAG " a%u test=rpass_ds stage=setup target_hr=0x%08lx ds_hr=0x%08lx rb_hr=0x%08lx "
          "pass_hr=0x%08lx vb_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx depth_pitch=%u stencil_pitch=%u "
          "ds_total=%llu\n",
          idx, (unsigned long)th, (unsigned long)dsh, (unsigned long)rbh, (unsigned long)ph,
          (unsigned long)vb_hr, (unsigned long)rs_hr, (unsigned long)pso_hr, ds.fp[0].Footprint.RowPitch,
          ds.fp[1].Footprint.RowPitch, (unsigned long long)ds.total);
   if (FAILED(th) || FAILED(dsh) || FAILED(rbh)) {
      ok = 0;
      snprintf(why, sizeof(why), "target_hr=0x%08lx ds_hr=0x%08lx rb_hr=0x%08lx", (unsigned long)th,
               (unsigned long)dsh, (unsigned long)rbh);
   } else if (FAILED(ph)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_hr=0x%08lx", (unsigned long)ph);
   } else if (FAILED(vb_hr) || FAILED(rs_hr) || FAILED(pso_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "vb_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx", (unsigned long)vb_hr,
               (unsigned long)rs_hr, (unsigned long)pso_hr);
   } else if (d12p_x12_rpass_ready(idx, "rpass_ds", &pass)) {
      ID3D12GraphicsCommandList *cl = pass.base.list;
      const D3D12_VERTEX_BUFFER_VIEW vbv = d12p_draw_vbv(vb, (UINT)sizeof(verts), 20);

      d12p_compute_transition(cl, t.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
      d12p_compute_transition(cl, ds.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_DEPTH_WRITE);
      cl->lpVtbl->ClearDepthStencilView(cl, ds.view,
                                        D3D12_CLEAR_FLAG_DEPTH | D3D12_CLEAR_FLAG_STENCIL, 1.0f, 7, 0, NULL);
      cl->lpVtbl->SetGraphicsRootSignature(cl, rs);
      cl->lpVtbl->SetPipelineState(cl, pso);
      d12p_draw_viewport(cl, 0.0f, 0.0f, (float)D12P_DRAW_SIZE, (float)D12P_DRAW_SIZE);
      d12p_draw_scissor(cl, 0, 0, (LONG)D12P_DRAW_SIZE, (LONG)D12P_DRAW_SIZE);
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, &vbv);
      memset(&rt, 0, sizeof(rt));
      rt.cpuDescriptor = t.view;
      rt.BeginningAccess = d12p_x12_begin_access(D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_CLEAR,
                                                 DXGI_FORMAT_R8G8B8A8_UNORM, clear);
      rt.EndingAccess = d12p_x12_end_access(D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_PRESERVE);
      memset(&dsdesc, 0, sizeof(dsdesc));
      dsdesc.cpuDescriptor = ds.view;
      dsdesc.DepthBeginningAccess = d12p_x12_begin_access(D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_CLEAR,
                                                          DXGI_FORMAT_D24_UNORM_S8_UINT, depth_clear);
      dsdesc.StencilBeginningAccess =
         d12p_x12_begin_access(D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_NO_ACCESS, DXGI_FORMAT_UNKNOWN, NULL);
      dsdesc.DepthEndingAccess = d12p_x12_end_access(D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_PRESERVE);
      dsdesc.StencilEndingAccess = d12p_x12_end_access(D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_NO_ACCESS);
      pass.list4->lpVtbl->BeginRenderPass(pass.list4, 1, &rt, &dsdesc, D3D12_RENDER_PASS_FLAG_NONE);
      cl->lpVtbl->DrawInstanced(cl, 12, 1, 0, 0);
      pass.list4->lpVtbl->EndRenderPass(pass.list4);
      d12p_x12_copy(cl, &t, D3D12_RESOURCE_STATE_RENDER_TARGET);
      d12p_x12_copy(cl, &ds, D3D12_RESOURCE_STATE_DEPTH_WRITE);
      ok = d12p_x12_run(idx, "rpass_ds", dev, &pass, why, sizeof(why));
      if (ok) {
         g_x12_left_color = d12p_x12_color;
         g_x12_right_color = d12p_x12_black;
         ok = d12p_x12_judge(idx, "rpass_ds", &t, 0, d12p_x12_want_lr, why, sizeof(why));
      }
      if (ok) {
         read_hr = d12p_x12_read_ds(&ds, depth, stencil);
         /* 两个平面都判：深度按左半 0.25、右半 0.5；模板平面 4096 个像素全为 7。
          * 通道的模板是 NO_ACCESS，驱动若整幅清掉模板，这里会数出不符的像素。 */
         for (unsigned y = 0; y < D12P_DRAW_SIZE; y++) {
            for (unsigned x = 0; x < D12P_DRAW_SIZE; x++) {
               const float want = x < D12P_DRAW_SIZE / 2u ? 0.25f : 0.5f;

               if (depth[y * D12P_DRAW_SIZE + x] < want - 4.0f / 16777215.0f ||
                   depth[y * D12P_DRAW_SIZE + x] > want + 4.0f / 16777215.0f)
                  depth_bad++;
               if (stencil[y * D12P_DRAW_SIZE + x] != 7u)
                  stencil_bad++;
            }
         }
         printf(D12P_X12_TAG " a%u test=rpass_ds stage=ds read_hr=0x%08lx depth_l=%.6f depth_r=%.6f depth_bad=%u "
                "stencil_l=%u stencil_r=%u stencil_bad=%u\n",
                idx, (unsigned long)read_hr, depth[D12P_DRAW_SIZE / 2u * D12P_DRAW_SIZE + 16u],
                depth[D12P_DRAW_SIZE / 2u * D12P_DRAW_SIZE + 48u], depth_bad,
                stencil[D12P_DRAW_SIZE / 2u * D12P_DRAW_SIZE + 16u],
                stencil[D12P_DRAW_SIZE / 2u * D12P_DRAW_SIZE + 48u], stencil_bad);
         if (FAILED(read_hr)) {
            ok = 0;
            snprintf(why, sizeof(why), "ds read_hr=0x%08lx", (unsigned long)read_hr);
         } else if (depth_bad != 0) {
            ok = 0;
            snprintf(why, sizeof(why), "depth_bad=%u", depth_bad);
         } else if (stencil_bad != 0) {
            ok = 0;
            snprintf(why, sizeof(why), "stencil_bad=%u", stencil_bad);
         }
      }
   }

   d12p_x12_finish("rpass_ds", ok, ok ? "" : why);
   d12p_x12_pass_destroy(&pass);
   d12p_x12_target_destroy(&t);
   d12p_x12_target_destroy(&ds);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
}

/* 4 采样目标 CLEAR + 画，结束 RESOLVE 到单采样目的（整幅或带 SrcRect 与目的偏移），
 * 与对同一内容调 ResolveSubresource / ResolveSubresourceRegion 的参照逐像素比对，且目的
 * 里与黑色不同的像素数恰是左半四边形落在比对区域里的像素数。 */
static void
d12p_x12_rpass_resolve_run(unsigned idx, ID3D12Device *dev, int rect)
{
   static const float clear[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
   static D3D12_RECT src_rect = { 8, 8, 40, 40 }; /* ResolveSubresourceRegion 要可写的指针 */
   static const D3D12_INPUT_ELEMENT_DESC elems[2] = {
      { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
   };
   const D3D12_INPUT_LAYOUT_DESC layout = { elems, 2 };
   const struct d12p_pso_dxil *vs = d12p_gfx_find("gfx_input_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_color_ps");
   const char *test = rect ? "rpass_resolve_rect" : "rpass_resolve";
   const unsigned x0 = rect ? 4u : 0u;
   const unsigned y0 = rect ? 4u : 0u;
   const unsigned x1 = rect ? 36u : D12P_DRAW_SIZE;
   const unsigned y1 = rect ? 36u : D12P_DRAW_SIZE;
   /* 左半四边形落在比对区域里的像素数：整张是 32 列 × 64 行，源矩形里是 24 列 × 32 行 */
   const unsigned want_drawn = rect ? 768u : 2048u;
   float verts[6][5];
   D12P_X12_TARGET msaa, dst, msaa_ref, dst_ref;
   D12P_X12_PASS pass;
   D3D12_RENDER_PASS_RENDER_TARGET_DESC rt;
   D3D12_RENDER_PASS_ENDING_ACCESS_RESOLVE_SUBRESOURCE_PARAMETERS sub;
   D3D12_RENDER_PASS_ENDING_ACCESS_RESOLVE_PARAMETERS rp;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12Resource *vb = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   const char *stage = "";
   char why[192] = "";
   HRESULT mh, dh, mrh, drh, ph, vb_hr = E_FAIL, rs_hr = E_FAIL, pso_hr = E_FAIL;
   unsigned judged = 0, diff = 0, moved = 0;
   int ok = 1;

   /* 带 SrcRect 的解析要可编程采样位置层级不低于 1 */
   if (rect && g_x12_caps.sample_positions_tier < 1u) {
      char reason[64];

      snprintf(reason, sizeof(reason), "ProgrammableSamplePositionsTier=%u", g_x12_caps.sample_positions_tier);
      d12p_x12_skip(idx, test, reason);
      return;
   }
   d12p_x12_quad(verts, 0, -1.0f, -1.0f, 0.0f, 1.0f, 0.0f);
   mh = d12p_x12_target_create(dev, DXGI_FORMAT_R8G8B8A8_UNORM, 1, 4, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                               D12P_X12_VIEW_RTV, 0, &msaa, &stage);
   dh = d12p_x12_target_create(dev, DXGI_FORMAT_R8G8B8A8_UNORM, 1, 1, D3D12_RESOURCE_FLAG_NONE,
                               D12P_X12_VIEW_NONE, 1, &dst, &stage);
   mrh = d12p_x12_target_create(dev, DXGI_FORMAT_R8G8B8A8_UNORM, 1, 4, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                                D12P_X12_VIEW_RTV, 0, &msaa_ref, &stage);
   drh = d12p_x12_target_create(dev, DXGI_FORMAT_R8G8B8A8_UNORM, 1, 1, D3D12_RESOURCE_FLAG_NONE,
                                D12P_X12_VIEW_NONE, 1, &dst_ref, &stage);
   ph = d12p_x12_pass_create(dev, &pass);
   if (d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps))
      vb_hr = d12p_draw_upload(dev, verts, sizeof(verts), &vb);
   if (SUCCEEDED(vb_hr)) {
      d12p_gfx_fill_ia_rs(&ver);
      stage = "rs";
      rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
      if (SUCCEEDED(rs_hr) && rs != NULL) {
         /* 画进 4 采样的目标：管线状态的采样数要与渲染目标的相同（两份不一致时绘制
          * 结果没有定义），所以不取 d12p_draw_pso_create 的单采样。其余与它相同：剔除
          * 关、深度关、一个 R8G8B8A8_UNORM 渲染目标。 */
         D3D12_RASTERIZER_DESC rast;
         D3D12_DEPTH_STENCIL_DESC dsstate;
         const DXGI_FORMAT rtv = DXGI_FORMAT_R8G8B8A8_UNORM;
         D12P_GFX_DESC pd;

         d12p_gfx_default_rasterizer(&rast);
         rast.CullMode = D3D12_CULL_MODE_NONE;
         d12p_gfx_default_depth_stencil(&dsstate);
         dsstate.DepthEnable = FALSE;
         dsstate.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
         memset(&pd, 0, sizeof(pd));
         pd.vs = vs;
         pd.ps = ps;
         pd.sample_mask = 0xffffffffu;
         pd.topo = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
         pd.nrt = 1;
         pd.rtv = &rtv;
         pd.dsv = DXGI_FORMAT_UNKNOWN;
         pd.layout = &layout;
         pd.sample_count = 4;
         pso_hr = d12p_gfx_create(dev, rs, &pd, &pso);
         if (SUCCEEDED(pso_hr) && pso == NULL)
            pso_hr = E_FAIL;
      }
   }
   printf(D12P_X12_TAG " a%u test=%s stage=setup msaa_hr=0x%08lx dst_hr=0x%08lx ref_msaa_hr=0x%08lx ref_dst_hr=0x%08lx "
          "pass_hr=0x%08lx vb_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx\n",
          idx, test, (unsigned long)mh, (unsigned long)dh, (unsigned long)mrh, (unsigned long)drh,
          (unsigned long)ph, (unsigned long)vb_hr, (unsigned long)rs_hr, (unsigned long)pso_hr);
   if (FAILED(mh) || FAILED(dh) || FAILED(mrh) || FAILED(drh)) {
      ok = 0;
      snprintf(why, sizeof(why), "msaa_hr=0x%08lx dst_hr=0x%08lx ref_msaa_hr=0x%08lx ref_dst_hr=0x%08lx",
               (unsigned long)mh, (unsigned long)dh, (unsigned long)mrh, (unsigned long)drh);
   } else if (FAILED(ph)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_hr=0x%08lx", (unsigned long)ph);
   } else if (FAILED(vb_hr) || FAILED(rs_hr) || FAILED(pso_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "vb_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx", (unsigned long)vb_hr,
               (unsigned long)rs_hr, (unsigned long)pso_hr);
   } else if (rect && pass.list1 == NULL) {
      ok = 0;
      d12p_x12_skip(idx, test, "no_list1");
   } else if (d12p_x12_rpass_ready(idx, test, &pass)) {
      ID3D12GraphicsCommandList *cl = pass.base.list;
      const D3D12_VERTEX_BUFFER_VIEW vbv = d12p_draw_vbv(vb, (UINT)sizeof(verts), 20);

      /* 通道这一遍：MSAA 目标 CLEAR + 画左半，结束 RESOLVE 到 dst */
      d12p_compute_transition(cl, msaa.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
      d12p_compute_transition(cl, dst.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RESOLVE_DEST);
      cl->lpVtbl->SetGraphicsRootSignature(cl, rs);
      cl->lpVtbl->SetPipelineState(cl, pso);
      d12p_draw_viewport(cl, 0.0f, 0.0f, (float)D12P_DRAW_SIZE, (float)D12P_DRAW_SIZE);
      d12p_draw_scissor(cl, 0, 0, (LONG)D12P_DRAW_SIZE, (LONG)D12P_DRAW_SIZE);
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, &vbv);
      memset(&sub, 0, sizeof(sub));
      sub.SrcSubresource = 0;
      sub.DstSubresource = 0;
      sub.DstX = rect ? 4u : 0u;
      sub.DstY = rect ? 4u : 0u;
      if (rect)
         sub.SrcRect = src_rect;
      memset(&rp, 0, sizeof(rp));
      rp.pSrcResource = msaa.tex;
      rp.pDstResource = dst.tex;
      rp.SubresourceCount = 1;
      rp.pSubresourceParameters = &sub;
      rp.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
      rp.ResolveMode = D3D12_RESOLVE_MODE_AVERAGE;
      rp.PreserveResolveSource = FALSE;
      memset(&rt, 0, sizeof(rt));
      rt.cpuDescriptor = msaa.view;
      rt.BeginningAccess = d12p_x12_begin_access(D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_CLEAR,
                                                 DXGI_FORMAT_R8G8B8A8_UNORM, clear);
      memset(&rt.EndingAccess, 0, sizeof(rt.EndingAccess));
      rt.EndingAccess.Type = D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_RESOLVE;
      rt.EndingAccess.Resolve = rp;
      pass.list4->lpVtbl->BeginRenderPass(pass.list4, 1, &rt, NULL, D3D12_RENDER_PASS_FLAG_NONE);
      cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);
      pass.list4->lpVtbl->EndRenderPass(pass.list4);
      d12p_x12_copy(cl, &dst, D3D12_RESOURCE_STATE_RESOLVE_DEST);

      /* 参照这一遍：同样画进另一张 MSAA 目标，再调 ResolveSubresource(Region) */
      d12p_compute_transition(cl, msaa_ref.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
      cl->lpVtbl->OMSetRenderTargets(cl, 1, &msaa_ref.view, FALSE, NULL);
      cl->lpVtbl->ClearRenderTargetView(cl, msaa_ref.view, clear, 0, NULL);
      cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);
      d12p_compute_transition(cl, msaa_ref.tex, D3D12_RESOURCE_STATE_RENDER_TARGET,
                              D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
      d12p_compute_transition(cl, dst_ref.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RESOLVE_DEST);
      if (rect)
         pass.list1->lpVtbl->ResolveSubresourceRegion(pass.list1, dst_ref.tex, 0, 4, 4, msaa_ref.tex, 0,
                                                      &src_rect, DXGI_FORMAT_R8G8B8A8_UNORM,
                                                      D3D12_RESOLVE_MODE_AVERAGE);
      else
         cl->lpVtbl->ResolveSubresource(cl, dst_ref.tex, 0, msaa_ref.tex, 0, DXGI_FORMAT_R8G8B8A8_UNORM);
      d12p_x12_copy(cl, &dst_ref, D3D12_RESOURCE_STATE_RESOLVE_DEST);

      ok = d12p_x12_run(idx, test, dev, &pass, why, sizeof(why));
      if (ok) {
         const HRESULT chr = d12p_x12_compare(&dst, 0, &dst_ref, 0, x0, y0, x1, y1, &judged, &diff, &moved);
         HRESULT mh2 = E_FAIL;
         unsigned moved2 = 0;

         if (SUCCEEDED(chr))
            mh2 = d12p_x12_count_moved(&dst, 0, x0, y0, x1, y1, &moved2);
         printf(D12P_X12_TAG " a%u test=%s stage=compare compare_hr=0x%08lx judged=%u diff=%u drawn=%u\n", idx, test,
                (unsigned long)chr, judged, diff, moved2);
         if (FAILED(chr) || FAILED(mh2)) {
            ok = 0;
            snprintf(why, sizeof(why), "compare_hr=0x%08lx moved_hr=0x%08lx", (unsigned long)chr,
                     (unsigned long)mh2);
         } else if (diff != 0) {
            ok = 0;
            snprintf(why, sizeof(why), "judged=%u diff=%u", judged, diff);
         } else if (moved2 != want_drawn) {
            /* 只判"与参照相同"不够：通道一遍与参照一遍画得同样不全时两份照样相同。目的里
             * 与黑色不同的像素数必须恰是左半四边形落在比对区域里的像素数。 */
            ok = 0;
            snprintf(why, sizeof(why), "drawn=%u want=%u", moved2, want_drawn);
         }
      }
   }

   d12p_x12_finish(test, ok, ok ? "" : why);
   d12p_x12_pass_destroy(&pass);
   d12p_x12_target_destroy(&msaa);
   d12p_x12_target_destroy(&dst);
   d12p_x12_target_destroy(&msaa_ref);
   d12p_x12_target_destroy(&dst_ref);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
}

/* 整幅解析与带 SrcRect 的解析各是一个子测试，共用一个例程。 */
static void
d12p_x12_rpass_resolve(unsigned idx, ID3D12Device *dev)
{
   d12p_x12_rpass_resolve_run(idx, dev, 0);
}

static void
d12p_x12_rpass_resolve_rect(unsigned idx, ID3D12Device *dev)
{
   d12p_x12_rpass_resolve_run(idx, dev, 1);
}

/* 列表 A 带挂起位、列表 B 带恢复位，一次提交；与不挂起的单通道参照逐像素相同。 */
static void
d12p_x12_rpass_suspend(unsigned idx, ID3D12Device *dev)
{
   static const float clear[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
   static const D3D12_INPUT_ELEMENT_DESC elems[2] = {
      { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
   };
   const D3D12_INPUT_LAYOUT_DESC layout = { elems, 2 };
   const struct d12p_pso_dxil *vs = d12p_gfx_find("gfx_input_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_color_ps");
   float verts[12][5];
   D12P_X12_TARGET t, ref;
   D12P_X12_PASS pass;
   D3D12_RENDER_PASS_RENDER_TARGET_DESC rt;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12CommandAllocator *alloc_a = NULL, *alloc_b = NULL, *alloc_c = NULL;
   ID3D12GraphicsCommandList *la = NULL, *lb = NULL, *lc = NULL;
   ID3D12GraphicsCommandList4 *l4a = NULL, *l4b = NULL, *l4c = NULL;
   ID3D12Resource *vb = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   const char *stage = "";
   char why[192] = "";
   HRESULT th, rh, ph, ah, bh, ch, vb_hr = E_FAIL, rs_hr = E_FAIL, pso_hr = E_FAIL;
   unsigned judged = 0, diff = 0, moved = 0;
   int ok = 1;

   d12p_x12_quad(verts, 0, -1.0f, -1.0f, 0.0f, 1.0f, 0.0f);
   d12p_x12_quad(verts, 6, 0.0f, -1.0f, 1.0f, 1.0f, 0.0f);
   th = d12p_x12_target_create(dev, DXGI_FORMAT_R8G8B8A8_UNORM, 1, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                               D12P_X12_VIEW_RTV, 1, &t, &stage);
   rh = d12p_x12_target_create(dev, DXGI_FORMAT_R8G8B8A8_UNORM, 1, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                               D12P_X12_VIEW_RTV, 1, &ref, &stage);
   ph = d12p_x12_pass_create(dev, &pass);
   ah = d12p_x12_list_create(dev, &alloc_a, &la, &l4a);
   bh = d12p_x12_list_create(dev, &alloc_b, &lb, &l4b);
   ch = d12p_x12_list_create(dev, &alloc_c, &lc, &l4c);
   if (d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps))
      vb_hr = d12p_draw_upload(dev, verts, sizeof(verts), &vb);
   if (SUCCEEDED(vb_hr)) {
      d12p_gfx_fill_ia_rs(&ver);
      stage = "rs";
      rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
      if (SUCCEEDED(rs_hr) && rs != NULL) {
         pso_hr = d12p_draw_pso_create(dev, rs, vs, ps, D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
                                       D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED, &layout, NULL, NULL,
                                       DXGI_FORMAT_UNKNOWN, &pso);
         if (SUCCEEDED(pso_hr) && pso == NULL)
            pso_hr = E_FAIL;
      }
   }
   printf(D12P_X12_TAG " a%u test=rpass_suspend stage=setup target_hr=0x%08lx ref_hr=0x%08lx pass_hr=0x%08lx "
          "list_hr=0x%08lx,0x%08lx,0x%08lx vb_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx\n",
          idx, (unsigned long)th, (unsigned long)rh, (unsigned long)ph, (unsigned long)ah, (unsigned long)bh,
          (unsigned long)ch, (unsigned long)vb_hr, (unsigned long)rs_hr, (unsigned long)pso_hr);
   if (FAILED(th) || FAILED(rh)) {
      ok = 0;
      snprintf(why, sizeof(why), "target_hr=0x%08lx ref_hr=0x%08lx", (unsigned long)th, (unsigned long)rh);
   } else if (FAILED(ph) || FAILED(ah) || FAILED(bh) || FAILED(ch)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_hr=0x%08lx list_hr=0x%08lx,0x%08lx,0x%08lx", (unsigned long)ph,
               (unsigned long)ah, (unsigned long)bh, (unsigned long)ch);
   } else if (FAILED(vb_hr) || FAILED(rs_hr) || FAILED(pso_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "vb_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx", (unsigned long)vb_hr,
               (unsigned long)rs_hr, (unsigned long)pso_hr);
   } else if (d12p_x12_rpass_ready(idx, "rpass_suspend", &pass)) {
      const D3D12_VERTEX_BUFFER_VIEW vbv = d12p_draw_vbv(vb, (UINT)sizeof(verts), 20);
      ID3D12GraphicsCommandList *lists[3];

      /* 列表 A：清、画左半，带挂起位结束 */
      d12p_compute_transition(la, t.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
      la->lpVtbl->SetGraphicsRootSignature(la, rs);
      la->lpVtbl->SetPipelineState(la, pso);
      d12p_draw_viewport(la, 0.0f, 0.0f, (float)D12P_DRAW_SIZE, (float)D12P_DRAW_SIZE);
      d12p_draw_scissor(la, 0, 0, (LONG)D12P_DRAW_SIZE, (LONG)D12P_DRAW_SIZE);
      la->lpVtbl->IASetPrimitiveTopology(la, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      la->lpVtbl->IASetVertexBuffers(la, 0, 1, &vbv);
      memset(&rt, 0, sizeof(rt));
      rt.cpuDescriptor = t.view;
      rt.BeginningAccess = d12p_x12_begin_access(D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_CLEAR,
                                                 DXGI_FORMAT_R8G8B8A8_UNORM, clear);
      rt.EndingAccess = d12p_x12_end_access(D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_PRESERVE);
      l4a->lpVtbl->BeginRenderPass(l4a, 1, &rt, NULL, D3D12_RENDER_PASS_FLAG_SUSPENDING_PASS);
      la->lpVtbl->DrawInstanced(la, 6, 1, 0, 0);
      l4a->lpVtbl->EndRenderPass(l4a);

      /* 列表 B：恢复通道是第一项命令（中间没有屏障），画右半 */
      memset(&rt, 0, sizeof(rt));
      rt.cpuDescriptor = t.view;
      rt.BeginningAccess = d12p_x12_begin_access(D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_PRESERVE,
                                                 DXGI_FORMAT_R8G8B8A8_UNORM, NULL);
      rt.EndingAccess = d12p_x12_end_access(D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_PRESERVE);
      l4b->lpVtbl->BeginRenderPass(l4b, 1, &rt, NULL, D3D12_RENDER_PASS_FLAG_RESUMING_PASS);
      lb->lpVtbl->SetGraphicsRootSignature(lb, rs);
      lb->lpVtbl->SetPipelineState(lb, pso);
      d12p_draw_viewport(lb, 0.0f, 0.0f, (float)D12P_DRAW_SIZE, (float)D12P_DRAW_SIZE);
      d12p_draw_scissor(lb, 0, 0, (LONG)D12P_DRAW_SIZE, (LONG)D12P_DRAW_SIZE);
      lb->lpVtbl->IASetPrimitiveTopology(lb, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      lb->lpVtbl->IASetVertexBuffers(lb, 0, 1, &vbv);
      lb->lpVtbl->DrawInstanced(lb, 6, 1, 6, 0);
      l4b->lpVtbl->EndRenderPass(l4b);
      d12p_x12_copy(lb, &t, D3D12_RESOURCE_STATE_RENDER_TARGET);

      /* 列表 C：不挂起的参照，一次通道画两半 */
      d12p_compute_transition(lc, ref.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
      lc->lpVtbl->SetGraphicsRootSignature(lc, rs);
      lc->lpVtbl->SetPipelineState(lc, pso);
      d12p_draw_viewport(lc, 0.0f, 0.0f, (float)D12P_DRAW_SIZE, (float)D12P_DRAW_SIZE);
      d12p_draw_scissor(lc, 0, 0, (LONG)D12P_DRAW_SIZE, (LONG)D12P_DRAW_SIZE);
      lc->lpVtbl->IASetPrimitiveTopology(lc, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      lc->lpVtbl->IASetVertexBuffers(lc, 0, 1, &vbv);
      memset(&rt, 0, sizeof(rt));
      rt.cpuDescriptor = ref.view;
      rt.BeginningAccess = d12p_x12_begin_access(D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_CLEAR,
                                                 DXGI_FORMAT_R8G8B8A8_UNORM, clear);
      rt.EndingAccess = d12p_x12_end_access(D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_PRESERVE);
      l4c->lpVtbl->BeginRenderPass(l4c, 1, &rt, NULL, D3D12_RENDER_PASS_FLAG_NONE);
      lc->lpVtbl->DrawInstanced(lc, 12, 1, 0, 0);
      l4c->lpVtbl->EndRenderPass(l4c);
      d12p_x12_copy(lc, &ref, D3D12_RESOURCE_STATE_RENDER_TARGET);

      lists[0] = la;
      lists[1] = lb;
      lists[2] = lc;
      ok = d12p_x12_run_lists(idx, "rpass_suspend", dev, pass.base.queue, lists, 3, why, sizeof(why));
      if (ok) {
         const HRESULT chr =
            d12p_x12_compare(&t, 0, &ref, 0, 0, 0, D12P_DRAW_SIZE, D12P_DRAW_SIZE, &judged, &diff, &moved);

         printf(D12P_X12_TAG " a%u test=rpass_suspend stage=compare compare_hr=0x%08lx judged=%u diff=%u drawn=%u\n",
                idx, (unsigned long)chr, judged, diff, moved);
         if (FAILED(chr)) {
            ok = 0;
            snprintf(why, sizeof(why), "compare_hr=0x%08lx", (unsigned long)chr);
         } else if (diff != 0) {
            ok = 0;
            snprintf(why, sizeof(why), "judged=%u diff=%u", judged, diff);
         } else if (moved == 0) {
            ok = 0;
            snprintf(why, sizeof(why), "suspend/resume output is empty");
         }
      }
   }

   d12p_x12_finish("rpass_suspend", ok, ok ? "" : why);
   d12p_x12_pass_destroy(&pass);
   d12p_x12_target_destroy(&t);
   d12p_x12_target_destroy(&ref);
   if (l4a != NULL)
      l4a->lpVtbl->Release(l4a);
   if (l4b != NULL)
      l4b->lpVtbl->Release(l4b);
   if (l4c != NULL)
      l4c->lpVtbl->Release(l4c);
   if (la != NULL)
      la->lpVtbl->Release(la);
   if (lb != NULL)
      lb->lpVtbl->Release(lb);
   if (lc != NULL)
      lc->lpVtbl->Release(lc);
   if (alloc_a != NULL)
      alloc_a->lpVtbl->Release(alloc_a);
   if (alloc_b != NULL)
      alloc_b->lpVtbl->Release(alloc_b);
   if (alloc_c != NULL)
      alloc_c->lpVtbl->Release(alloc_c);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
}

/* ---- 动态状态的三个入口 ---------------------------------------------------- */

/* 模板清 2、EQUAL、不剔除；左半正面四边形、右半背面四边形。
 * OMSetFrontAndBackStencilRef(1, 2) 只画右半， (2, 1) 只画左半。 */
static void
d12p_x12_opt_stencil_fb(unsigned idx, ID3D12Device *dev)
{
   static const float clear[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
   static const D3D12_INPUT_ELEMENT_DESC elems[2] = {
      { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
   };
   const D3D12_INPUT_LAYOUT_DESC layout = { elems, 2 };
   const struct d12p_pso_dxil *vs = d12p_gfx_find("gfx_input_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_color_ps");
   float verts[12][5];
   D12P_X12_TARGET a, b, ds;
   D12P_X12_PASS pass;
   D3D12_DEPTH_STENCIL_DESC dsstate;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12Resource *vb = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   const char *stage = "";
   char why[192] = "";
   HRESULT ah, bh, dsh, ph, vb_hr = E_FAIL, rs_hr = E_FAIL, pso_hr = E_FAIL;
   int ok = 1;

   if (!g_x12_caps.stencil_ref_mask) {
      d12p_x12_skip(idx, "opt_stencil_fb", "independent_stencil_ref");
      return;
   }
   /* 左半按正面（顺时针）绕向，右半按背面绕向 */
   d12p_x12_quad(verts, 0, -1.0f, -1.0f, 0.0f, 1.0f, 0.0f);
   d12p_x12_quad_back(verts, 6, 0.0f, -1.0f, 1.0f, 1.0f, 0.0f);
   ah = d12p_x12_target_create(dev, DXGI_FORMAT_R8G8B8A8_UNORM, 1, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                               D12P_X12_VIEW_RTV, 1, &a, &stage);
   bh = d12p_x12_target_create(dev, DXGI_FORMAT_R8G8B8A8_UNORM, 1, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                               D12P_X12_VIEW_RTV, 1, &b, &stage);
   dsh = d12p_x12_target_create(dev, DXGI_FORMAT_D24_UNORM_S8_UINT, 1, 1, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL,
                                D12P_X12_VIEW_DSV, 0, &ds, &stage);
   ph = d12p_x12_pass_create(dev, &pass);
   if (d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps))
      vb_hr = d12p_draw_upload(dev, verts, sizeof(verts), &vb);
   if (SUCCEEDED(vb_hr) && pass.list8 != NULL) {
      d12p_gfx_default_depth_stencil(&dsstate);
      dsstate.DepthEnable = FALSE;
      dsstate.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
      dsstate.StencilEnable = TRUE;
      dsstate.StencilReadMask = 0xff;
      dsstate.StencilWriteMask = 0;
      dsstate.FrontFace.StencilFunc = D3D12_COMPARISON_FUNC_EQUAL;
      dsstate.FrontFace.StencilFailOp = D3D12_STENCIL_OP_KEEP;
      dsstate.FrontFace.StencilDepthFailOp = D3D12_STENCIL_OP_KEEP;
      dsstate.FrontFace.StencilPassOp = D3D12_STENCIL_OP_KEEP;
      dsstate.BackFace = dsstate.FrontFace;
      d12p_gfx_fill_ia_rs(&ver);
      stage = "rs";
      rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
      if (SUCCEEDED(rs_hr) && rs != NULL) {
         pso_hr = d12p_draw_pso_create(dev, rs, vs, ps, D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
                                       D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED, &layout, NULL, &dsstate,
                                       DXGI_FORMAT_D24_UNORM_S8_UINT, &pso);
         if (SUCCEEDED(pso_hr) && pso == NULL)
            pso_hr = E_FAIL;
      }
   }
   printf(D12P_X12_TAG " a%u test=opt_stencil_fb stage=setup a_hr=0x%08lx b_hr=0x%08lx ds_hr=0x%08lx "
          "pass_hr=0x%08lx vb_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx list8=%u\n",
          idx, (unsigned long)ah, (unsigned long)bh, (unsigned long)dsh, (unsigned long)ph, (unsigned long)vb_hr,
          (unsigned long)rs_hr, (unsigned long)pso_hr, pass.list8 != NULL);
   if (FAILED(ah) || FAILED(bh) || FAILED(dsh)) {
      ok = 0;
      snprintf(why, sizeof(why), "a_hr=0x%08lx b_hr=0x%08lx ds_hr=0x%08lx", (unsigned long)ah, (unsigned long)bh,
               (unsigned long)dsh);
   } else if (FAILED(ph)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_hr=0x%08lx", (unsigned long)ph);
   } else if (pass.list8 == NULL) {
      ok = 0;
      d12p_x12_skip(idx, "opt_stencil_fb", "no_stencil_ref_list");
   } else if (FAILED(vb_hr) || FAILED(rs_hr) || FAILED(pso_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "vb_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx", (unsigned long)vb_hr,
               (unsigned long)rs_hr, (unsigned long)pso_hr);
   } else if (ok) {
      ID3D12GraphicsCommandList *cl = pass.base.list;
      const D3D12_VERTEX_BUFFER_VIEW vbv = d12p_draw_vbv(vb, (UINT)sizeof(verts), 20);

      d12p_compute_transition(cl, a.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
      d12p_compute_transition(cl, b.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
      d12p_compute_transition(cl, ds.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_DEPTH_WRITE);
      cl->lpVtbl->ClearDepthStencilView(cl, ds.view,
                                        D3D12_CLEAR_FLAG_DEPTH | D3D12_CLEAR_FLAG_STENCIL, 1.0f, 2, 0, NULL);
      cl->lpVtbl->ClearRenderTargetView(cl, a.view, clear, 0, NULL);
      cl->lpVtbl->ClearRenderTargetView(cl, b.view, clear, 0, NULL);
      cl->lpVtbl->SetGraphicsRootSignature(cl, rs);
      cl->lpVtbl->SetPipelineState(cl, pso);
      d12p_draw_viewport(cl, 0.0f, 0.0f, (float)D12P_DRAW_SIZE, (float)D12P_DRAW_SIZE);
      d12p_draw_scissor(cl, 0, 0, (LONG)D12P_DRAW_SIZE, (LONG)D12P_DRAW_SIZE);
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, &vbv);
      /* 正面参考值 1、背面 2：只有背面（右半）通过 */
      cl->lpVtbl->OMSetRenderTargets(cl, 1, &a.view, FALSE, &ds.view);
      pass.list8->lpVtbl->OMSetFrontAndBackStencilRef(pass.list8, 1, 2);
      cl->lpVtbl->DrawInstanced(cl, 12, 1, 0, 0);
      /* 正面参考值 2、背面 1：只有正面（左半）通过 */
      cl->lpVtbl->OMSetRenderTargets(cl, 1, &b.view, FALSE, &ds.view);
      pass.list8->lpVtbl->OMSetFrontAndBackStencilRef(pass.list8, 2, 1);
      cl->lpVtbl->DrawInstanced(cl, 12, 1, 0, 0);
      d12p_x12_copy(cl, &a, D3D12_RESOURCE_STATE_RENDER_TARGET);
      d12p_x12_copy(cl, &b, D3D12_RESOURCE_STATE_RENDER_TARGET);
      ok = d12p_x12_run(idx, "opt_stencil_fb", dev, &pass, why, sizeof(why));
      if (ok) {
         g_x12_left_color = d12p_x12_black;
         g_x12_right_color = d12p_x12_color;
         ok = d12p_x12_judge(idx, "opt_stencil_fb", &a, 0, d12p_x12_want_lr, why, sizeof(why));
      }
      if (ok) {
         g_x12_left_color = d12p_x12_color;
         g_x12_right_color = d12p_x12_black;
         ok = d12p_x12_judge(idx, "opt_stencil_fb", &b, 0, d12p_x12_want_lr, why, sizeof(why));
      }
   }

   d12p_x12_finish("opt_stencil_fb", ok, ok ? "" : why);
   d12p_x12_pass_destroy(&pass);
   d12p_x12_target_destroy(&a);
   d12p_x12_target_destroy(&b);
   d12p_x12_target_destroy(&ds);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
}

/* D16_UNORM 清 0.5，管线状态带 DYNAMIC_DEPTH_BIAS、DepthBias=0、LESS 画 z=0.5：
 * 管线状态刚设过时不画；RSSetDepthBias(-1000, 0, 0) 之后画；再设同一个管线状态又不画。 */
static void
d12p_x12_opt_depth_bias(unsigned idx, ID3D12Device *dev)
{
   static const float clear[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
   static const D3D12_INPUT_ELEMENT_DESC elems[2] = {
      { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
   };
   const D3D12_INPUT_LAYOUT_DESC layout = { elems, 2 };
   const struct d12p_pso_dxil *vs = d12p_gfx_find("gfx_input_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_color_ps");
   float verts[6][5];
   D12P_X12_TARGET a, b, c, ds;
   D12P_X12_PASS pass;
   D3D12_DEPTH_STENCIL_DESC dsstate;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12Resource *vb = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   const char *stage = "";
   char why[192] = "";
   HRESULT ah, bh, ch, dsh, ph, vb_hr = E_FAIL, rs_hr = E_FAIL, pso_hr = E_FAIL;
   int ok = 1;

   if (!g_x12_caps.dynamic_depth_bias) {
      d12p_x12_skip(idx, "opt_depth_bias", "dynamic_depth_bias");
      return;
   }
   d12p_x12_quad(verts, 0, -1.0f, -1.0f, 1.0f, 1.0f, 0.5f);
   ah = d12p_x12_target_create(dev, DXGI_FORMAT_R8G8B8A8_UNORM, 1, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                               D12P_X12_VIEW_RTV, 1, &a, &stage);
   bh = d12p_x12_target_create(dev, DXGI_FORMAT_R8G8B8A8_UNORM, 1, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                               D12P_X12_VIEW_RTV, 1, &b, &stage);
   ch = d12p_x12_target_create(dev, DXGI_FORMAT_R8G8B8A8_UNORM, 1, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                               D12P_X12_VIEW_RTV, 1, &c, &stage);
   dsh = d12p_x12_target_create(dev, DXGI_FORMAT_D16_UNORM, 1, 1, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL,
                                D12P_X12_VIEW_DSV, 0, &ds, &stage);
   ph = d12p_x12_pass_create(dev, &pass);
   if (d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps))
      vb_hr = d12p_draw_upload(dev, verts, sizeof(verts), &vb);
   if (SUCCEEDED(vb_hr) && pass.list9 != NULL) {
      d12p_gfx_default_depth_stencil(&dsstate);
      dsstate.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
      d12p_gfx_fill_ia_rs(&ver);
      stage = "rs";
      rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
      if (SUCCEEDED(rs_hr) && rs != NULL) {
         D3D12_GRAPHICS_PIPELINE_STATE_DESC desc;

         memset(&desc, 0, sizeof(desc));
         desc.pRootSignature = rs;
         desc.VS.pShaderBytecode = vs->bytes;
         desc.VS.BytecodeLength = vs->size;
         desc.PS.pShaderBytecode = ps->bytes;
         desc.PS.BytecodeLength = ps->size;
         d12p_gfx_default_blend(&desc.BlendState);
         d12p_gfx_default_rasterizer(&desc.RasterizerState);
         desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
         desc.RasterizerState.DepthBias = 0;
         desc.RasterizerState.DepthBiasClamp = 0.0f;
         desc.RasterizerState.SlopeScaledDepthBias = 0.0f;
         desc.DepthStencilState = dsstate;
         desc.SampleMask = 0xffffffffu;
         desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
         desc.NumRenderTargets = 1;
         desc.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
         desc.DSVFormat = DXGI_FORMAT_D16_UNORM;
         desc.SampleDesc.Count = 1;
         desc.InputLayout = layout;
         /* 深度偏移按动态状态设：标上这一位，RSSetDepthBias 才被采用 */
         desc.Flags = D3D12_PIPELINE_STATE_FLAG_DYNAMIC_DEPTH_BIAS;
         pso_hr = dev->lpVtbl->CreateGraphicsPipelineState(dev, &desc, &IID_ID3D12PipelineState, (void **)&pso);
         if (SUCCEEDED(pso_hr) && pso == NULL)
            pso_hr = E_FAIL;
      }
   }
   printf(D12P_X12_TAG " a%u test=opt_depth_bias stage=setup a_hr=0x%08lx b_hr=0x%08lx c_hr=0x%08lx ds_hr=0x%08lx "
          "pass_hr=0x%08lx vb_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx list9=%u\n",
          idx, (unsigned long)ah, (unsigned long)bh, (unsigned long)ch, (unsigned long)dsh, (unsigned long)ph,
          (unsigned long)vb_hr, (unsigned long)rs_hr, (unsigned long)pso_hr, pass.list9 != NULL);
   if (FAILED(ah) || FAILED(bh) || FAILED(ch) || FAILED(dsh)) {
      ok = 0;
      snprintf(why, sizeof(why), "a_hr=0x%08lx b_hr=0x%08lx c_hr=0x%08lx ds_hr=0x%08lx", (unsigned long)ah,
               (unsigned long)bh, (unsigned long)ch, (unsigned long)dsh);
   } else if (FAILED(ph)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_hr=0x%08lx", (unsigned long)ph);
   } else if (pass.list9 == NULL) {
      ok = 0;
      d12p_x12_skip(idx, "opt_depth_bias", "no_depth_bias_list");
   } else if (FAILED(vb_hr) || FAILED(rs_hr) || FAILED(pso_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "vb_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx", (unsigned long)vb_hr,
               (unsigned long)rs_hr, (unsigned long)pso_hr);
   } else if (ok) {
      ID3D12GraphicsCommandList *cl = pass.base.list;
      const D3D12_VERTEX_BUFFER_VIEW vbv = d12p_draw_vbv(vb, (UINT)sizeof(verts), 20);

      d12p_compute_transition(cl, a.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
      d12p_compute_transition(cl, b.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
      d12p_compute_transition(cl, c.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
      d12p_compute_transition(cl, ds.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_DEPTH_WRITE);
      cl->lpVtbl->ClearRenderTargetView(cl, a.view, clear, 0, NULL);
      cl->lpVtbl->ClearRenderTargetView(cl, b.view, clear, 0, NULL);
      cl->lpVtbl->ClearRenderTargetView(cl, c.view, clear, 0, NULL);
      cl->lpVtbl->SetGraphicsRootSignature(cl, rs);
      d12p_draw_viewport(cl, 0.0f, 0.0f, (float)D12P_DRAW_SIZE, (float)D12P_DRAW_SIZE);
      d12p_draw_scissor(cl, 0, 0, (LONG)D12P_DRAW_SIZE, (LONG)D12P_DRAW_SIZE);
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, &vbv);
      /* 管线状态刚设过：DepthBias 为 0，z 与清好的深度相等，LESS 不通过 */
      cl->lpVtbl->ClearDepthStencilView(cl, ds.view, D3D12_CLEAR_FLAG_DEPTH, 0.5f, 0, 0, NULL);
      cl->lpVtbl->OMSetRenderTargets(cl, 1, &a.view, FALSE, &ds.view);
      cl->lpVtbl->SetPipelineState(cl, pso);
      cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);
      /* 列表设过深度偏移：取列表的三个值 */
      cl->lpVtbl->ClearDepthStencilView(cl, ds.view, D3D12_CLEAR_FLAG_DEPTH, 0.5f, 0, 0, NULL);
      cl->lpVtbl->OMSetRenderTargets(cl, 1, &b.view, FALSE, &ds.view);
      pass.list9->lpVtbl->RSSetDepthBias(pass.list9, -1000, 0.0f, 0.0f);
      cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);
      /* 再设同一个管线状态之后：深度偏移回到管线状态的值 */
      cl->lpVtbl->ClearDepthStencilView(cl, ds.view, D3D12_CLEAR_FLAG_DEPTH, 0.5f, 0, 0, NULL);
      cl->lpVtbl->OMSetRenderTargets(cl, 1, &c.view, FALSE, &ds.view);
      cl->lpVtbl->SetPipelineState(cl, pso);
      cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);
      d12p_x12_copy(cl, &a, D3D12_RESOURCE_STATE_RENDER_TARGET);
      d12p_x12_copy(cl, &b, D3D12_RESOURCE_STATE_RENDER_TARGET);
      d12p_x12_copy(cl, &c, D3D12_RESOURCE_STATE_RENDER_TARGET);
      ok = d12p_x12_run(idx, "opt_depth_bias", dev, &pass, why, sizeof(why));
      if (ok) {
         g_x12_left_color = d12p_x12_black;
         g_x12_right_color = d12p_x12_black;
         ok = d12p_x12_judge(idx, "opt_depth_bias", &a, 0, d12p_x12_want_lr, why, sizeof(why));
      }
      if (ok) {
         g_x12_left_color = d12p_x12_color;
         g_x12_right_color = d12p_x12_color;
         ok = d12p_x12_judge(idx, "opt_depth_bias", &b, 0, d12p_x12_want_lr, why, sizeof(why));
      }
      if (ok) {
         g_x12_left_color = d12p_x12_black;
         g_x12_right_color = d12p_x12_black;
         ok = d12p_x12_judge(idx, "opt_depth_bias", &c, 0, d12p_x12_want_lr, why, sizeof(why));
      }
   }

   d12p_x12_finish("opt_depth_bias", ok, ok ? "" : why);
   d12p_x12_pass_destroy(&pass);
   d12p_x12_target_destroy(&a);
   d12p_x12_target_destroy(&b);
   d12p_x12_target_destroy(&c);
   d12p_x12_target_destroy(&ds);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
}

/* 条带切断的两份管线状态：一份标成动态（IBStripCutValue 取 DISABLED）、一份静态。
 * d12p_draw_pso_create 不带管线状态的标志位，这两份在这里自建。 */
static HRESULT
d12p_x12_pso_strip_cut(ID3D12Device *dev, ID3D12RootSignature *rs, const struct d12p_pso_dxil *vs,
                       const struct d12p_pso_dxil *ps, const D3D12_INPUT_LAYOUT_DESC *layout,
                       D3D12_INDEX_BUFFER_STRIP_CUT_VALUE cut, D3D12_PIPELINE_STATE_FLAGS flags,
                       ID3D12PipelineState **pso)
{
   D3D12_GRAPHICS_PIPELINE_STATE_DESC desc;

   *pso = NULL;
   memset(&desc, 0, sizeof(desc));
   desc.pRootSignature = rs;
   desc.VS.pShaderBytecode = vs->bytes;
   desc.VS.BytecodeLength = vs->size;
   desc.PS.pShaderBytecode = ps->bytes;
   desc.PS.BytecodeLength = ps->size;
   d12p_gfx_default_blend(&desc.BlendState);
   d12p_gfx_default_rasterizer(&desc.RasterizerState);
   desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
   d12p_gfx_default_depth_stencil(&desc.DepthStencilState);
   desc.DepthStencilState.DepthEnable = FALSE;
   desc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
   desc.SampleMask = 0xffffffffu;
   desc.IBStripCutValue = cut;
   desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
   desc.NumRenderTargets = 1;
   desc.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
   desc.DSVFormat = DXGI_FORMAT_UNKNOWN;
   desc.SampleDesc.Count = 1;
   desc.InputLayout = *layout;
   desc.Flags = flags;
   return dev->lpVtbl->CreateGraphicsPipelineState(dev, &desc, &IID_ID3D12PipelineState, (void **)pso);
}

/* 16 位索引、条带切断 0xFFFF 在中间；管线状态带 DYNAMIC_INDEX_BUFFER_STRIP_CUT、
 * IBStripCutValue=DISABLED，调 IASetIndexBufferStripCutValue(0xFFFF) 之后画，
 * 与静态 0xFFFF 的管线状态画出的参照逐像素相同。 */
static void
d12p_x12_opt_strip_cut(unsigned idx, ID3D12Device *dev)
{
   static const float verts[12][5] = {
      { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },  { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
      { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },  { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
      { -1.0f, 1.0f, 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f, 0.0f, 0.0f },
      { -1.0f, 0.0f, 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f },
      { 0.5f, -0.5f, 0.0f, 0.0f, 0.0f }, { 1.0f, -0.5f, 0.0f, 0.0f, 0.0f },
      { 0.5f, -1.0f, 0.0f, 0.0f, 0.0f }, { 1.0f, -1.0f, 0.0f, 0.0f, 0.0f },
   };
   static const unsigned short indices[11] = {
      0xaaaau, 0xbbbbu, 0u, 1u, 2u, 3u, 0xffffu, 4u, 5u, 6u, 7u,
   };
   static const D3D12_INPUT_ELEMENT_DESC elems[2] = {
      { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
   };
   const D3D12_INPUT_LAYOUT_DESC layout = { elems, 2 };
   const struct d12p_pso_dxil *vs = d12p_gfx_find("gfx_input_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_color_ps");
   D12P_X12_TARGET a, b;
   D12P_X12_PASS pass;
   D3D12_INDEX_BUFFER_VIEW ibv;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12Resource *vb = NULL, *ib = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso_dyn = NULL, *pso_static = NULL;
   const char *stage = "";
   char why[192] = "";
   HRESULT ah, bh, ph, vb_hr = E_FAIL, ib_hr = E_FAIL, rs_hr = E_FAIL, dyn_hr = E_FAIL, static_hr = E_FAIL;
   unsigned judged = 0, diff = 0, moved = 0;
   int ok = 1;

   if (!g_x12_caps.dynamic_strip_cut) {
      d12p_x12_skip(idx, "opt_strip_cut", "dynamic_strip_cut");
      return;
   }
   ah = d12p_x12_target_create(dev, DXGI_FORMAT_R8G8B8A8_UNORM, 1, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                               D12P_X12_VIEW_RTV, 1, &a, &stage);
   bh = d12p_x12_target_create(dev, DXGI_FORMAT_R8G8B8A8_UNORM, 1, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                               D12P_X12_VIEW_RTV, 1, &b, &stage);
   ph = d12p_x12_pass_create(dev, &pass);
   if (d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps)) {
      vb_hr = d12p_draw_upload(dev, verts, sizeof(verts), &vb);
      if (SUCCEEDED(vb_hr))
         ib_hr = d12p_draw_upload(dev, indices, sizeof(indices), &ib);
   }
   if (SUCCEEDED(ib_hr) && pass.list9 != NULL) {
      d12p_gfx_fill_ia_rs(&ver);
      stage = "rs";
      rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
      if (SUCCEEDED(rs_hr) && rs != NULL) {
         dyn_hr = d12p_x12_pso_strip_cut(dev, rs, vs, ps, &layout, D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED,
                                         D3D12_PIPELINE_STATE_FLAG_DYNAMIC_INDEX_BUFFER_STRIP_CUT, &pso_dyn);
         if (SUCCEEDED(dyn_hr) && pso_dyn == NULL)
            dyn_hr = E_FAIL;
         static_hr = d12p_x12_pso_strip_cut(dev, rs, vs, ps, &layout, D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_0xFFFF,
                                            D3D12_PIPELINE_STATE_FLAG_NONE, &pso_static);
         if (SUCCEEDED(static_hr) && pso_static == NULL)
            static_hr = E_FAIL;
      }
   }
   printf(D12P_X12_TAG " a%u test=opt_strip_cut stage=setup a_hr=0x%08lx b_hr=0x%08lx pass_hr=0x%08lx vb_hr=0x%08lx "
          "ib_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx,0x%08lx list9=%u\n",
          idx, (unsigned long)ah, (unsigned long)bh, (unsigned long)ph, (unsigned long)vb_hr, (unsigned long)ib_hr,
          (unsigned long)rs_hr, (unsigned long)dyn_hr, (unsigned long)static_hr, pass.list9 != NULL);
   if (FAILED(ah) || FAILED(bh)) {
      ok = 0;
      snprintf(why, sizeof(why), "a_hr=0x%08lx b_hr=0x%08lx", (unsigned long)ah, (unsigned long)bh);
   } else if (FAILED(ph)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_hr=0x%08lx", (unsigned long)ph);
   } else if (pass.list9 == NULL) {
      ok = 0;
      d12p_x12_skip(idx, "opt_strip_cut", "no_strip_cut_list");
   } else if (FAILED(vb_hr) || FAILED(ib_hr) || FAILED(rs_hr) || FAILED(dyn_hr) || FAILED(static_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "vb_hr=0x%08lx ib_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx,0x%08lx",
               (unsigned long)vb_hr, (unsigned long)ib_hr, (unsigned long)rs_hr, (unsigned long)dyn_hr,
               (unsigned long)static_hr);
   } else if (ok) {
      ID3D12GraphicsCommandList *cl = pass.base.list;
      const D3D12_VERTEX_BUFFER_VIEW vbv = d12p_draw_vbv(vb, (UINT)sizeof(verts), 20);

      memset(&ibv, 0, sizeof(ibv));
      ibv.BufferLocation = ib->lpVtbl->GetGPUVirtualAddress(ib);
      ibv.SizeInBytes = (UINT)sizeof(indices);
      ibv.Format = DXGI_FORMAT_R16_UINT;
      d12p_compute_transition(cl, a.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
      d12p_compute_transition(cl, b.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
      cl->lpVtbl->SetGraphicsRootSignature(cl, rs);
      d12p_draw_viewport(cl, 0.0f, 0.0f, (float)D12P_DRAW_SIZE, (float)D12P_DRAW_SIZE);
      d12p_draw_scissor(cl, 0, 0, (LONG)D12P_DRAW_SIZE, (LONG)D12P_DRAW_SIZE);
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
      cl->lpVtbl->IASetVertexBuffers(cl, 0, 1, &vbv);
      cl->lpVtbl->IASetIndexBuffer(cl, &ibv);
      /* 动态一遍：管线状态 DISABLED，入口设 0xFFFF */
      cl->lpVtbl->OMSetRenderTargets(cl, 1, &a.view, FALSE, NULL);
      cl->lpVtbl->ClearRenderTargetView(cl, a.view, d12p_x12_black_f, 0, NULL);
      cl->lpVtbl->SetPipelineState(cl, pso_dyn);
      pass.list9->lpVtbl->IASetIndexBufferStripCutValue(pass.list9, D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_0xFFFF);
      cl->lpVtbl->DrawIndexedInstanced(cl, 9, 1, 2, 4, 0);
      /* 静态一遍：管线状态 0xFFFF */
      cl->lpVtbl->OMSetRenderTargets(cl, 1, &b.view, FALSE, NULL);
      cl->lpVtbl->ClearRenderTargetView(cl, b.view, d12p_x12_black_f, 0, NULL);
      cl->lpVtbl->SetPipelineState(cl, pso_static);
      cl->lpVtbl->DrawIndexedInstanced(cl, 9, 1, 2, 4, 0);
      d12p_x12_copy(cl, &a, D3D12_RESOURCE_STATE_RENDER_TARGET);
      d12p_x12_copy(cl, &b, D3D12_RESOURCE_STATE_RENDER_TARGET);
      ok = d12p_x12_run(idx, "opt_strip_cut", dev, &pass, why, sizeof(why));
      if (ok)
         ok = d12p_x12_judge(idx, "opt_strip_cut", &a, 0, d12p_x12_want_cut, why, sizeof(why));
      if (ok) {
         const HRESULT chr =
            d12p_x12_compare(&a, 0, &b, 0, 0, 0, D12P_DRAW_SIZE, D12P_DRAW_SIZE, &judged, &diff, &moved);

         printf(D12P_X12_TAG " a%u test=opt_strip_cut stage=compare compare_hr=0x%08lx judged=%u diff=%u drawn=%u\n",
                idx, (unsigned long)chr, judged, diff, moved);
         if (FAILED(chr) || diff != 0) {
            ok = 0;
            snprintf(why, sizeof(why), "compare_hr=0x%08lx diff=%u", (unsigned long)chr, diff);
         }
      }
   }

   d12p_x12_finish("opt_strip_cut", ok, ok ? "" : why);
   d12p_x12_pass_destroy(&pass);
   d12p_x12_target_destroy(&a);
   d12p_x12_target_destroy(&b);
   if (pso_dyn != NULL)
      pso_dyn->lpVtbl->Release(pso_dyn);
   if (pso_static != NULL)
      pso_static->lpVtbl->Release(pso_static);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (ib != NULL)
      ib->lpVtbl->Release(ib);
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
}

/* Bundle 里录设管线状态、三角形列表、顶点缓冲、RSSetDepthBias(-1000, 0, 0) 与一次绘制，画进
 * 第一张目标：深度偏移在 Bundle 里能用。调用方列表随后换第二张目标、重清深度 0.5，不再设
 * 管线状态、拓扑、顶点缓冲与深度偏移，直接再画一次：Bundle 里设的这些状态在执行之后留在
 * 调用方。两张都应整张着色（管线状态的 DepthBias 为 0、比较 LESS，z=0.5 对深度 0.5 不通过；
 * 深度偏移 -1000 使它通过）。
 *
 * 绘制要用的管线状态与图元拓扑在 Bundle 里自己设：Bundle 不继承调用方的这两项，开始执行时管线
 * 状态是运行时的缺省初始状态、拓扑是未定义。根签名、视口与裁剪框由调用方设，Bundle 继承（视口
 * 与裁剪框不能在 Bundle 里设）。深度偏移要设在设管线状态之后：设管线状态会把深度偏移带回管线
 * 状态的值。 */
static void
d12p_x12_opt_bundle(unsigned idx, ID3D12Device *dev)
{
   static const float clear[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
   static const D3D12_INPUT_ELEMENT_DESC elems[2] = {
      { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
   };
   const D3D12_INPUT_LAYOUT_DESC layout = { elems, 2 };
   const struct d12p_pso_dxil *vs = d12p_gfx_find("gfx_input_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_color_ps");
   float verts[6][5];
   D12P_X12_TARGET a, b, ds;
   D12P_X12_PASS pass;
   D3D12_DEPTH_STENCIL_DESC dsstate;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12CommandAllocator *balloc = NULL;
   ID3D12GraphicsCommandList *blist = NULL;
   ID3D12GraphicsCommandList9 *blist9 = NULL;
   ID3D12Resource *vb = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   const char *stage = "";
   char why[192] = "";
   HRESULT ah, bh, dsh, ph, vb_hr = E_FAIL, rs_hr = E_FAIL, pso_hr = E_FAIL, ba_hr = E_FAIL, bl_hr = E_FAIL,
                                bc_hr = E_FAIL;
   int ok = 1;

   if (!g_x12_caps.dynamic_depth_bias) {
      d12p_x12_skip(idx, "opt_bundle", "dynamic_depth_bias");
      return;
   }
   d12p_x12_quad(verts, 0, -1.0f, -1.0f, 1.0f, 1.0f, 0.5f);
   ah = d12p_x12_target_create(dev, DXGI_FORMAT_R8G8B8A8_UNORM, 1, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                               D12P_X12_VIEW_RTV, 1, &a, &stage);
   bh = d12p_x12_target_create(dev, DXGI_FORMAT_R8G8B8A8_UNORM, 1, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                               D12P_X12_VIEW_RTV, 1, &b, &stage);
   dsh = d12p_x12_target_create(dev, DXGI_FORMAT_D16_UNORM, 1, 1, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL,
                                D12P_X12_VIEW_DSV, 0, &ds, &stage);
   ph = d12p_x12_pass_create(dev, &pass);
   if (d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps))
      vb_hr = d12p_draw_upload(dev, verts, sizeof(verts), &vb);
   if (SUCCEEDED(vb_hr)) {
      d12p_gfx_default_depth_stencil(&dsstate);
      dsstate.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
      d12p_gfx_fill_ia_rs(&ver);
      stage = "rs";
      rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
      if (SUCCEEDED(rs_hr) && rs != NULL) {
         D3D12_GRAPHICS_PIPELINE_STATE_DESC desc;

         memset(&desc, 0, sizeof(desc));
         desc.pRootSignature = rs;
         desc.VS.pShaderBytecode = vs->bytes;
         desc.VS.BytecodeLength = vs->size;
         desc.PS.pShaderBytecode = ps->bytes;
         desc.PS.BytecodeLength = ps->size;
         d12p_gfx_default_blend(&desc.BlendState);
         d12p_gfx_default_rasterizer(&desc.RasterizerState);
         desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
         desc.DepthStencilState = dsstate;
         desc.SampleMask = 0xffffffffu;
         desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
         desc.NumRenderTargets = 1;
         desc.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
         desc.DSVFormat = DXGI_FORMAT_D16_UNORM;
         desc.SampleDesc.Count = 1;
         desc.InputLayout = layout;
         /* Bundle 里设的深度偏移要生效，管线状态同样标上动态深度偏移 */
         desc.Flags = D3D12_PIPELINE_STATE_FLAG_DYNAMIC_DEPTH_BIAS;
         pso_hr = dev->lpVtbl->CreateGraphicsPipelineState(dev, &desc, &IID_ID3D12PipelineState, (void **)&pso);
         if (SUCCEEDED(pso_hr) && pso == NULL)
            pso_hr = E_FAIL;
      }
   }
   if (SUCCEEDED(pso_hr)) {
      stage = "bundle";
      ba_hr = dev->lpVtbl->CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_BUNDLE, &IID_ID3D12CommandAllocator,
                                                  (void **)&balloc);
      if (SUCCEEDED(ba_hr) && balloc != NULL) {
         bl_hr = dev->lpVtbl->CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_BUNDLE, balloc, NULL,
                                                &IID_ID3D12GraphicsCommandList, (void **)&blist);
         if (SUCCEEDED(bl_hr) && blist != NULL) {
            blist->lpVtbl->QueryInterface(blist, &IID_ID3D12GraphicsCommandList9, (void **)&blist9);
            if (blist9 != NULL) {
               const D3D12_VERTEX_BUFFER_VIEW vbv = d12p_draw_vbv(vb, (UINT)sizeof(verts), 20);

               /* 管线状态与拓扑在 Bundle 里自己设（Bundle 不继承调用方的）；深度偏移放在设
                * 管线状态之后；最后在 Bundle 里画一次。 */
               blist->lpVtbl->SetPipelineState(blist, pso);
               blist->lpVtbl->IASetPrimitiveTopology(blist, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
               blist->lpVtbl->IASetVertexBuffers(blist, 0, 1, &vbv);
               blist9->lpVtbl->RSSetDepthBias(blist9, -1000, 0.0f, 0.0f);
               blist->lpVtbl->DrawInstanced(blist, 6, 1, 0, 0);
               bc_hr = blist->lpVtbl->Close(blist);
            }
         }
      }
   }
   printf(D12P_X12_TAG " a%u test=opt_bundle stage=setup a_hr=0x%08lx b_hr=0x%08lx ds_hr=0x%08lx pass_hr=0x%08lx "
          "vb_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx bundle_alloc_hr=0x%08lx bundle_list_hr=0x%08lx "
          "bundle_close_hr=0x%08lx bundle_list9=%u\n",
          idx, (unsigned long)ah, (unsigned long)bh, (unsigned long)dsh, (unsigned long)ph, (unsigned long)vb_hr,
          (unsigned long)rs_hr, (unsigned long)pso_hr, (unsigned long)ba_hr, (unsigned long)bl_hr,
          (unsigned long)bc_hr, blist9 != NULL);
   if (FAILED(ah) || FAILED(bh) || FAILED(dsh)) {
      ok = 0;
      snprintf(why, sizeof(why), "a_hr=0x%08lx b_hr=0x%08lx ds_hr=0x%08lx", (unsigned long)ah, (unsigned long)bh,
               (unsigned long)dsh);
   } else if (FAILED(ph)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_hr=0x%08lx", (unsigned long)ph);
   } else if (FAILED(vb_hr) || FAILED(rs_hr) || FAILED(pso_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "vb_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx", (unsigned long)vb_hr,
               (unsigned long)rs_hr, (unsigned long)pso_hr);
   } else if (blist == NULL || blist9 == NULL) {
      ok = 0;
      d12p_x12_skip(idx, "opt_bundle", blist == NULL ? "bundle_create" : "no_depth_bias_list");
   } else if (FAILED(bc_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "bundle_close_hr=0x%08lx", (unsigned long)bc_hr);
   } else if (ok) {
      ID3D12GraphicsCommandList *cl = pass.base.list;

      d12p_compute_transition(cl, a.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
      d12p_compute_transition(cl, b.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
      d12p_compute_transition(cl, ds.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_DEPTH_WRITE);
      cl->lpVtbl->ClearRenderTargetView(cl, a.view, clear, 0, NULL);
      cl->lpVtbl->ClearRenderTargetView(cl, b.view, clear, 0, NULL);
      /* 调用方只设 Bundle 继承的三项：根签名、视口与裁剪框。管线状态、拓扑、顶点缓冲与
       * 深度偏移调用方一次也不设，两次绘制用的都只能是 Bundle 里的。 */
      cl->lpVtbl->SetGraphicsRootSignature(cl, rs);
      d12p_draw_viewport(cl, 0.0f, 0.0f, (float)D12P_DRAW_SIZE, (float)D12P_DRAW_SIZE);
      d12p_draw_scissor(cl, 0, 0, (LONG)D12P_DRAW_SIZE, (LONG)D12P_DRAW_SIZE);
      /* 第一张：执行 Bundle，Bundle 里的那次绘制画进它。 */
      cl->lpVtbl->ClearDepthStencilView(cl, ds.view, D3D12_CLEAR_FLAG_DEPTH, 0.5f, 0, 0, NULL);
      cl->lpVtbl->OMSetRenderTargets(cl, 1, &a.view, FALSE, &ds.view);
      cl->lpVtbl->ExecuteBundle(cl, blist);
      /* 第二张：重清深度、只换渲染目标，调用方直接再画一次。 */
      cl->lpVtbl->ClearDepthStencilView(cl, ds.view, D3D12_CLEAR_FLAG_DEPTH, 0.5f, 0, 0, NULL);
      cl->lpVtbl->OMSetRenderTargets(cl, 1, &b.view, FALSE, &ds.view);
      cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);
      d12p_x12_copy(cl, &a, D3D12_RESOURCE_STATE_RENDER_TARGET);
      d12p_x12_copy(cl, &b, D3D12_RESOURCE_STATE_RENDER_TARGET);
      ok = d12p_x12_run(idx, "opt_bundle", dev, &pass, why, sizeof(why));
      if (ok) {
         /* 两张各判各的，两张的读回行都打出来：第一张黑是 Bundle 里没画上，第二张黑是没带出
          * 到调用方。读回行先 a 后 b。 */
         char why_a[192] = "", why_b[192] = "";
         int ok_a, ok_b;

         g_x12_left_color = d12p_x12_color;
         g_x12_right_color = d12p_x12_color;
         ok_a = d12p_x12_judge(idx, "opt_bundle", &a, 0, d12p_x12_want_lr, why_a, sizeof(why_a));
         ok_b = d12p_x12_judge(idx, "opt_bundle", &b, 0, d12p_x12_want_lr, why_b, sizeof(why_b));
         ok = ok_a && ok_b;
         if (!ok_a)
            snprintf(why, sizeof(why), "in_bundle %s", why_a);
         else if (!ok_b)
            snprintf(why, sizeof(why), "after_bundle %s", why_b);
      }
   }

   d12p_x12_finish("opt_bundle", ok, ok ? "" : why);
   d12p_x12_pass_destroy(&pass);
   d12p_x12_target_destroy(&a);
   d12p_x12_target_destroy(&b);
   d12p_x12_target_destroy(&ds);
   if (blist9 != NULL)
      blist9->lpVtbl->Release(blist9);
   if (blist != NULL)
      blist->lpVtbl->Release(blist);
   if (balloc != NULL)
      balloc->lpVtbl->Release(balloc);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (vb != NULL)
      vb->lpVtbl->Release(vb);
}

/* ---- 视图实例化 ------------------------------------------------------------
 * 管线状态只能经 D3D12_PIPELINE_STATE_STREAM_DESC 带 D3D12_VIEW_INSTANCING_DESC，因此
 * 这一组自建一份流描述。子对象是"类型在前、数据在后"，整个结构按 8 字节对齐（与
 * SDK 的 CD3DX12_PIPELINE_STATE_STREAM_SUBOBJECT 同一布局）。 */

typedef struct __declspec(align(8)) D12P_X12_SUB_RS {
   D3D12_PIPELINE_STATE_SUBOBJECT_TYPE type;
   ID3D12RootSignature *rs;
} D12P_X12_SUB_RS;

typedef struct __declspec(align(8)) D12P_X12_SUB_VS {
   D3D12_PIPELINE_STATE_SUBOBJECT_TYPE type;
   D3D12_SHADER_BYTECODE vs;
} D12P_X12_SUB_VS;

typedef struct __declspec(align(8)) D12P_X12_SUB_PS {
   D3D12_PIPELINE_STATE_SUBOBJECT_TYPE type;
   D3D12_SHADER_BYTECODE ps;
} D12P_X12_SUB_PS;

typedef struct __declspec(align(8)) D12P_X12_SUB_DSV {
   D3D12_PIPELINE_STATE_SUBOBJECT_TYPE type;
   DXGI_FORMAT format;
} D12P_X12_SUB_DSV;

typedef struct __declspec(align(8)) D12P_X12_SUB_RTV {
   D3D12_PIPELINE_STATE_SUBOBJECT_TYPE type;
   struct D3D12_RT_FORMAT_ARRAY formats;
} D12P_X12_SUB_RTV;

typedef struct __declspec(align(8)) D12P_X12_SUB_SAMPLE {
   D3D12_PIPELINE_STATE_SUBOBJECT_TYPE type;
   DXGI_SAMPLE_DESC sample;
} D12P_X12_SUB_SAMPLE;

typedef struct __declspec(align(8)) D12P_X12_SUB_UINT {
   D3D12_PIPELINE_STATE_SUBOBJECT_TYPE type;
   UINT value;
} D12P_X12_SUB_UINT;

typedef struct __declspec(align(8)) D12P_X12_SUB_TOPO {
   D3D12_PIPELINE_STATE_SUBOBJECT_TYPE type;
   D3D12_PRIMITIVE_TOPOLOGY_TYPE topo;
} D12P_X12_SUB_TOPO;

typedef struct __declspec(align(8)) D12P_X12_SUB_STRIP {
   D3D12_PIPELINE_STATE_SUBOBJECT_TYPE type;
   D3D12_INDEX_BUFFER_STRIP_CUT_VALUE value;
} D12P_X12_SUB_STRIP;

typedef struct __declspec(align(8)) D12P_X12_SUB_RAST {
   D3D12_PIPELINE_STATE_SUBOBJECT_TYPE type;
   D3D12_RASTERIZER_DESC state;
} D12P_X12_SUB_RAST;

typedef struct __declspec(align(8)) D12P_X12_SUB_BLEND {
   D3D12_PIPELINE_STATE_SUBOBJECT_TYPE type;
   D3D12_BLEND_DESC state;
} D12P_X12_SUB_BLEND;

typedef struct __declspec(align(8)) D12P_X12_SUB_DEPTH {
   D3D12_PIPELINE_STATE_SUBOBJECT_TYPE type;
   D3D12_DEPTH_STENCIL_DESC state;
} D12P_X12_SUB_DEPTH;

typedef struct __declspec(align(8)) D12P_X12_SUB_LAYOUT {
   D3D12_PIPELINE_STATE_SUBOBJECT_TYPE type;
   D3D12_INPUT_LAYOUT_DESC layout;
} D12P_X12_SUB_LAYOUT;

typedef struct __declspec(align(8)) D12P_X12_SUB_VI {
   D3D12_PIPELINE_STATE_SUBOBJECT_TYPE type;
   D3D12_VIEW_INSTANCING_DESC vi;
} D12P_X12_SUB_VI;

typedef struct __declspec(align(8)) D12P_X12_SUB_FLAGS {
   D3D12_PIPELINE_STATE_SUBOBJECT_TYPE type;
   D3D12_PIPELINE_STATE_FLAGS flags;
} D12P_X12_SUB_FLAGS;

typedef struct D12P_X12_PSO_STREAM {
   D12P_X12_SUB_RS rs;
   D12P_X12_SUB_VS vs;
   /* 外壳、域与几何三段与顶点段同一布局（类型加字节码），不用时字节码为空。 */
   D12P_X12_SUB_VS hs;
   D12P_X12_SUB_VS ds;
   D12P_X12_SUB_VS gs;
   D12P_X12_SUB_PS ps;
   D12P_X12_SUB_BLEND blend;
   D12P_X12_SUB_RAST rast;
   D12P_X12_SUB_DEPTH depth;
   D12P_X12_SUB_LAYOUT layout;
   D12P_X12_SUB_RTV rtv;
   D12P_X12_SUB_DSV dsv;
   D12P_X12_SUB_SAMPLE sample;
   D12P_X12_SUB_UINT mask;
   D12P_X12_SUB_UINT node;
   D12P_X12_SUB_TOPO topo;
   D12P_X12_SUB_STRIP strip;
   D12P_X12_SUB_FLAGS flags;
   D12P_X12_SUB_VI vi;
} D12P_X12_PSO_STREAM;

/* 建一份带视图实例化的图形管线状态（没有深度模板、一个 R8G8B8A8_UNORM 目标）。
 * hs、ds、gs 可为空（不用这一段）；topo 是管线状态的图元拓扑类型。 */
static HRESULT
d12p_x12_pso_vinst_stages(ID3D12Device *dev, ID3D12RootSignature *rs, const struct d12p_pso_dxil *vs,
                          const struct d12p_pso_dxil *hs, const struct d12p_pso_dxil *ds,
                          const struct d12p_pso_dxil *gs, const struct d12p_pso_dxil *ps,
                          D3D12_PRIMITIVE_TOPOLOGY_TYPE topo, const D3D12_VIEW_INSTANCING_DESC *vi,
                          ID3D12PipelineState **pso)
{
   ID3D12Device2 *dev2 = NULL;
   D12P_X12_PSO_STREAM s;
   D3D12_PIPELINE_STATE_STREAM_DESC desc;
   HRESULT hr;

   *pso = NULL;
   hr = dev->lpVtbl->QueryInterface(dev, &IID_ID3D12Device2, (void **)&dev2);
   if (FAILED(hr) || dev2 == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   memset(&s, 0, sizeof(s));
   s.rs.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_ROOT_SIGNATURE;
   s.rs.rs = rs;
   s.vs.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_VS;
   s.vs.vs.pShaderBytecode = vs->bytes;
   s.vs.vs.BytecodeLength = vs->size;
   s.hs.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_HS;
   s.ds.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DS;
   s.gs.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_GS;
   if (hs != NULL) {
      s.hs.vs.pShaderBytecode = hs->bytes;
      s.hs.vs.BytecodeLength = hs->size;
   }
   if (ds != NULL) {
      s.ds.vs.pShaderBytecode = ds->bytes;
      s.ds.vs.BytecodeLength = ds->size;
   }
   if (gs != NULL) {
      s.gs.vs.pShaderBytecode = gs->bytes;
      s.gs.vs.BytecodeLength = gs->size;
   }
   s.ps.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS;
   s.ps.ps.pShaderBytecode = ps->bytes;
   s.ps.ps.BytecodeLength = ps->size;
   s.blend.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_BLEND;
   d12p_gfx_default_blend(&s.blend.state);
   s.rast.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RASTERIZER;
   d12p_gfx_default_rasterizer(&s.rast.state);
   s.rast.state.CullMode = D3D12_CULL_MODE_NONE;
   s.depth.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL;
   d12p_gfx_default_depth_stencil(&s.depth.state);
   s.depth.state.DepthEnable = FALSE;
   s.depth.state.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
   s.depth.state.StencilEnable = FALSE;
   s.layout.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_INPUT_LAYOUT;
   s.layout.layout.pInputElementDescs = NULL;
   s.layout.layout.NumElements = 0;
   s.rtv.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RENDER_TARGET_FORMATS;
   s.rtv.formats.NumRenderTargets = 1;
   s.rtv.formats.RTFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
   s.dsv.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL_FORMAT;
   s.dsv.format = DXGI_FORMAT_UNKNOWN;
   s.sample.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_DESC;
   s.sample.sample.Count = 1;
   s.sample.sample.Quality = 0;
   s.mask.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_MASK;
   s.mask.value = 0xffffffffu;
   s.node.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_NODE_MASK;
   s.node.value = 0;
   s.topo.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PRIMITIVE_TOPOLOGY;
   s.topo.topo = topo;
   s.strip.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_IB_STRIP_CUT_VALUE;
   s.strip.value = D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED;
   s.flags.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_FLAGS;
   s.flags.flags = D3D12_PIPELINE_STATE_FLAG_NONE;
   s.vi.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_VIEW_INSTANCING;
   s.vi.vi = *vi;
   memset(&desc, 0, sizeof(desc));
   desc.SizeInBytes = sizeof(s);
   desc.pPipelineStateSubobjectStream = &s;
   hr = dev2->lpVtbl->CreatePipelineState(dev2, &desc, &IID_ID3D12PipelineState, (void **)pso);
   dev2->lpVtbl->Release(dev2);
   return hr;
}

/* 只有顶点与像素两段、三角形拓扑的一份。 */
static HRESULT
d12p_x12_pso_vinst(ID3D12Device *dev, ID3D12RootSignature *rs, const struct d12p_pso_dxil *vs,
                   const struct d12p_pso_dxil *ps, const D3D12_VIEW_INSTANCING_DESC *vi, ID3D12PipelineState **pso)
{
   return d12p_x12_pso_vinst_stages(dev, rs, vs, NULL, NULL, NULL, ps, D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE, vi,
                                    pso);
}

/* 视图实例化各项的共同前提：视口实例化层级 1 以上。返回 0 时已打 SKIP 行。 */
static int
d12p_x12_vinst_ready(unsigned idx, const char *test)
{
   if (g_x12_caps.view_instancing_tier == 0u) {
      d12p_x12_skip(idx, test, "view_instancing_tier");
      return 0;
   }
   return 1;
}

/* 建一份两层数组目标、一条通道与两条视口（左半与右半）。vp_count 为 1 时只设整张
 * 视口；为 2 时左半与右半各一个。 */
static void
d12p_x12_vp_setup(ID3D12GraphicsCommandList *cl, unsigned count)
{
   D3D12_VIEWPORT vp[2];
   D3D12_RECT sc[2];

   memset(vp, 0, sizeof(vp));
   memset(sc, 0, sizeof(sc));
   if (count == 1) {
      vp[0].Width = (float)D12P_DRAW_SIZE;
      vp[0].Height = (float)D12P_DRAW_SIZE;
      vp[0].MaxDepth = 1.0f;
      sc[0].right = (LONG)D12P_DRAW_SIZE;
      sc[0].bottom = (LONG)D12P_DRAW_SIZE;
   } else {
      vp[0].Width = (float)(D12P_DRAW_SIZE / 2u);
      vp[0].Height = (float)D12P_DRAW_SIZE;
      vp[0].MaxDepth = 1.0f;
      vp[1].TopLeftX = (float)(D12P_DRAW_SIZE / 2u);
      vp[1].Width = (float)(D12P_DRAW_SIZE / 2u);
      vp[1].Height = (float)D12P_DRAW_SIZE;
      vp[1].MaxDepth = 1.0f;
      sc[0].right = (LONG)(D12P_DRAW_SIZE / 2u);
      sc[0].bottom = (LONG)D12P_DRAW_SIZE;
      sc[1].left = (LONG)(D12P_DRAW_SIZE / 2u);
      sc[1].right = (LONG)D12P_DRAW_SIZE;
      sc[1].bottom = (LONG)D12P_DRAW_SIZE;
   }
   cl->lpVtbl->RSSetViewports(cl, count, vp);
   cl->lpVtbl->RSSetScissorRects(cl, count, sc);
}

/* two：两层数组目标、ViewInstanceCount=2、位置 (0,0) 与 (0,1)，着色器按 SV_ViewID
 * 把四边形放在左半或右半。第 0 层左半是视图 0 的颜色，第 1 层右半是视图 1 的颜色。 */
static void
d12p_x12_vinst_two(unsigned idx, ID3D12Device *dev)
{
   const struct d12p_pso_dxil *vs = d12p_x12_find("x12_vinst_half_vs");
   const struct d12p_pso_dxil *ps = d12p_x12_find("x12_vinst_ps");
   static const D3D12_VIEW_INSTANCE_LOCATION loc[2] = { { 0, 0 }, { 0, 1 } };
   D3D12_VIEW_INSTANCING_DESC vi;
   D12P_X12_TARGET t;
   D12P_X12_PASS pass;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   const char *stage = "";
   char why[192] = "";
   HRESULT th, ph, rs_hr = E_FAIL, pso_hr = E_FAIL;
   int ok = 1;

   if (!d12p_x12_vinst_ready(idx, "vinst_two"))
      return;
   th = d12p_x12_target_create(dev, DXGI_FORMAT_R8G8B8A8_UNORM, 2, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                               D12P_X12_VIEW_RTV, 1, &t, &stage);
   ph = d12p_x12_pass_create(dev, &pass);
   if (d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps)) {
      d12p_gfx_fill_ia_rs(&ver);
      stage = "rs";
      rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
      if (SUCCEEDED(rs_hr) && rs != NULL) {
         memset(&vi, 0, sizeof(vi));
         vi.ViewInstanceCount = 2;
         vi.pViewInstanceLocations = loc;
         vi.Flags = D3D12_VIEW_INSTANCING_FLAG_NONE;
         stage = "pso";
         pso_hr = d12p_x12_pso_vinst(dev, rs, vs, ps, &vi, &pso);
      }
   }
   printf(D12P_X12_TAG " a%u test=vinst_two stage=setup target_hr=0x%08lx pass_hr=0x%08lx rs_hr=0x%08lx "
          "pso_hr=0x%08lx\n",
          idx, (unsigned long)th, (unsigned long)ph, (unsigned long)rs_hr, (unsigned long)pso_hr);
   if (FAILED(th)) {
      ok = 0;
      snprintf(why, sizeof(why), "target hr=0x%08lx", (unsigned long)th);
   } else if (FAILED(ph)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_hr=0x%08lx", (unsigned long)ph);
   } else if (FAILED(rs_hr) || FAILED(pso_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "rs_hr=0x%08lx pso_hr=0x%08lx", (unsigned long)rs_hr, (unsigned long)pso_hr);
   } else if (ok) {
      ID3D12GraphicsCommandList *cl = pass.base.list;

      d12p_compute_transition(cl, t.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
      cl->lpVtbl->OMSetRenderTargets(cl, 1, &t.view, FALSE, NULL);
      cl->lpVtbl->ClearRenderTargetView(cl, t.view, d12p_x12_black_f, 0, NULL);
      cl->lpVtbl->SetGraphicsRootSignature(cl, rs);
      cl->lpVtbl->SetPipelineState(cl, pso);
      d12p_x12_vp_setup(cl, 1);
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);
      d12p_x12_copy(cl, &t, D3D12_RESOURCE_STATE_RENDER_TARGET);
      ok = d12p_x12_run(idx, "vinst_two", dev, &pass, why, sizeof(why));
      if (ok) {
         g_x12_left_color = d12p_x12_vi0;
         g_x12_right_color = d12p_x12_black;
         ok = d12p_x12_judge(idx, "vinst_two", &t, 0, d12p_x12_want_lr, why, sizeof(why));
      }
      if (ok) {
         g_x12_left_color = d12p_x12_black;
         g_x12_right_color = d12p_x12_vi1;
         ok = d12p_x12_judge(idx, "vinst_two", &t, 1, d12p_x12_want_lr, why, sizeof(why));
      }
   }

   d12p_x12_finish("vinst_two", ok, ok ? "" : why);
   d12p_x12_pass_destroy(&pass);
   d12p_x12_target_destroy(&t);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
}

/* vp：位置 (0,0) 与 (1,1)，两个视口（左半与右半），顶点着色器画整张的四边形。
 * 视图 0 只覆盖左半、视图 1 只覆盖右半。 */
static void
d12p_x12_vinst_vp(unsigned idx, ID3D12Device *dev)
{
   const struct d12p_pso_dxil *vs = d12p_x12_find("x12_vinst_full_vs");
   const struct d12p_pso_dxil *ps = d12p_x12_find("x12_vinst_ps");
   static const D3D12_VIEW_INSTANCE_LOCATION loc[2] = { { 0, 0 }, { 1, 1 } };
   D3D12_VIEW_INSTANCING_DESC vi;
   D12P_X12_TARGET t;
   D12P_X12_PASS pass;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   const char *stage = "";
   char why[192] = "";
   HRESULT th, ph, rs_hr = E_FAIL, pso_hr = E_FAIL;
   int ok = 1;

   if (!d12p_x12_vinst_ready(idx, "vinst_vp"))
      return;
   th = d12p_x12_target_create(dev, DXGI_FORMAT_R8G8B8A8_UNORM, 2, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                               D12P_X12_VIEW_RTV, 1, &t, &stage);
   ph = d12p_x12_pass_create(dev, &pass);
   if (d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps)) {
      d12p_gfx_fill_ia_rs(&ver);
      stage = "rs";
      rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
      if (SUCCEEDED(rs_hr) && rs != NULL) {
         memset(&vi, 0, sizeof(vi));
         vi.ViewInstanceCount = 2;
         vi.pViewInstanceLocations = loc;
         vi.Flags = D3D12_VIEW_INSTANCING_FLAG_NONE;
         stage = "pso";
         pso_hr = d12p_x12_pso_vinst(dev, rs, vs, ps, &vi, &pso);
      }
   }
   printf(D12P_X12_TAG " a%u test=vinst_vp stage=setup target_hr=0x%08lx pass_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx\n",
          idx, (unsigned long)th, (unsigned long)ph, (unsigned long)rs_hr, (unsigned long)pso_hr);
   if (FAILED(th)) {
      ok = 0;
      snprintf(why, sizeof(why), "target hr=0x%08lx", (unsigned long)th);
   } else if (FAILED(ph)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_hr=0x%08lx", (unsigned long)ph);
   } else if (FAILED(rs_hr) || FAILED(pso_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "rs_hr=0x%08lx pso_hr=0x%08lx", (unsigned long)rs_hr, (unsigned long)pso_hr);
   } else if (ok) {
      ID3D12GraphicsCommandList *cl = pass.base.list;

      d12p_compute_transition(cl, t.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
      cl->lpVtbl->OMSetRenderTargets(cl, 1, &t.view, FALSE, NULL);
      cl->lpVtbl->ClearRenderTargetView(cl, t.view, d12p_x12_black_f, 0, NULL);
      cl->lpVtbl->SetGraphicsRootSignature(cl, rs);
      cl->lpVtbl->SetPipelineState(cl, pso);
      d12p_x12_vp_setup(cl, 2);
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);
      d12p_x12_copy(cl, &t, D3D12_RESOURCE_STATE_RENDER_TARGET);
      ok = d12p_x12_run(idx, "vinst_vp", dev, &pass, why, sizeof(why));
      if (ok) {
         g_x12_left_color = d12p_x12_vi0;
         g_x12_right_color = d12p_x12_black;
         ok = d12p_x12_judge(idx, "vinst_vp", &t, 0, d12p_x12_want_lr, why, sizeof(why));
      }
      if (ok) {
         g_x12_left_color = d12p_x12_black;
         g_x12_right_color = d12p_x12_vi1;
         ok = d12p_x12_judge(idx, "vinst_vp", &t, 1, d12p_x12_want_lr, why, sizeof(why));
      }
   }

   d12p_x12_finish("vinst_vp", ok, ok ? "" : why);
   d12p_x12_pass_destroy(&pass);
   d12p_x12_target_destroy(&t);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
}

/* mask：管线状态带 ENABLE_VIEW_INSTANCE_MASKING；SetViewInstanceMask(0) 两层都不画，
 * 0x2 只画第 1 层，0x3 两层都画。三轮各画进一张两层目标。 */
static void
d12p_x12_vinst_mask(unsigned idx, ID3D12Device *dev)
{
   const struct d12p_pso_dxil *vs = d12p_x12_find("x12_vinst_half_vs");
   const struct d12p_pso_dxil *ps = d12p_x12_find("x12_vinst_ps");
   static const D3D12_VIEW_INSTANCE_LOCATION loc[2] = { { 0, 0 }, { 0, 1 } };
   static const UINT masks[3] = { 0u, 0x2u, 0x3u };
   D3D12_VIEW_INSTANCING_DESC vi;
   D12P_X12_TARGET t[3];
   D12P_X12_PASS pass;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   const char *stage = "";
   char why[192] = "";
   HRESULT th[3], ph, rs_hr = E_FAIL, pso_hr = E_FAIL;
   int ok = 1;

   memset(t, 0, sizeof(t));
   memset(th, 0, sizeof(th));
   if (!d12p_x12_vinst_ready(idx, "vinst_mask"))
      return;
   for (unsigned i = 0; i < 3; i++)
      th[i] = d12p_x12_target_create(dev, DXGI_FORMAT_R8G8B8A8_UNORM, 2, 1,
                                     D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, D12P_X12_VIEW_RTV, 1, &t[i], &stage);
   ph = d12p_x12_pass_create(dev, &pass);
   if (d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps)) {
      d12p_gfx_fill_ia_rs(&ver);
      stage = "rs";
      rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
      if (SUCCEEDED(rs_hr) && rs != NULL) {
         memset(&vi, 0, sizeof(vi));
         vi.ViewInstanceCount = 2;
         vi.pViewInstanceLocations = loc;
         vi.Flags = D3D12_VIEW_INSTANCING_FLAG_ENABLE_VIEW_INSTANCE_MASKING;
         stage = "pso";
         pso_hr = d12p_x12_pso_vinst(dev, rs, vs, ps, &vi, &pso);
      }
   }
   printf(D12P_X12_TAG " a%u test=vinst_mask stage=setup target_hr=0x%08lx,0x%08lx,0x%08lx pass_hr=0x%08lx "
          "rs_hr=0x%08lx pso_hr=0x%08lx\n",
          idx, (unsigned long)th[0], (unsigned long)th[1], (unsigned long)th[2], (unsigned long)ph,
          (unsigned long)rs_hr, (unsigned long)pso_hr);
   if (FAILED(th[0]) || FAILED(th[1]) || FAILED(th[2])) {
      ok = 0;
      snprintf(why, sizeof(why), "target_hr=0x%08lx,0x%08lx,0x%08lx", (unsigned long)th[0], (unsigned long)th[1],
               (unsigned long)th[2]);
   } else if (FAILED(ph)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_hr=0x%08lx", (unsigned long)ph);
   } else if (FAILED(rs_hr) || FAILED(pso_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "rs_hr=0x%08lx pso_hr=0x%08lx", (unsigned long)rs_hr, (unsigned long)pso_hr);
   } else if (ok) {
      ID3D12GraphicsCommandList *cl = pass.base.list;

      cl->lpVtbl->SetGraphicsRootSignature(cl, rs);
      cl->lpVtbl->SetPipelineState(cl, pso);
      d12p_x12_vp_setup(cl, 1);
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      for (unsigned i = 0; i < 3; i++) {
         d12p_compute_transition(cl, t[i].tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
         cl->lpVtbl->OMSetRenderTargets(cl, 1, &t[i].view, FALSE, NULL);
         cl->lpVtbl->ClearRenderTargetView(cl, t[i].view, d12p_x12_black_f, 0, NULL);
         pass.list1->lpVtbl->SetViewInstanceMask(pass.list1, masks[i]);
         cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);
         d12p_x12_copy(cl, &t[i], D3D12_RESOURCE_STATE_RENDER_TARGET);
      }
      ok = d12p_x12_run(idx, "vinst_mask", dev, &pass, why, sizeof(why));
      if (ok) {
         /* mask 0：两层都不画 */
         g_x12_left_color = d12p_x12_black;
         g_x12_right_color = d12p_x12_black;
         ok = d12p_x12_judge(idx, "vinst_mask", &t[0], 0, d12p_x12_want_lr, why, sizeof(why));
         if (ok)
            ok = d12p_x12_judge(idx, "vinst_mask", &t[0], 1, d12p_x12_want_lr, why, sizeof(why));
      }
      if (ok) {
         /* mask 0x2：只第 1 层（右半） */
         g_x12_left_color = d12p_x12_black;
         g_x12_right_color = d12p_x12_black;
         ok = d12p_x12_judge(idx, "vinst_mask", &t[1], 0, d12p_x12_want_lr, why, sizeof(why));
         if (ok) {
            g_x12_left_color = d12p_x12_black;
            g_x12_right_color = d12p_x12_vi1;
            ok = d12p_x12_judge(idx, "vinst_mask", &t[1], 1, d12p_x12_want_lr, why, sizeof(why));
         }
      }
      if (ok) {
         /* mask 0x3：两层都画 */
         g_x12_left_color = d12p_x12_vi0;
         g_x12_right_color = d12p_x12_black;
         ok = d12p_x12_judge(idx, "vinst_mask", &t[2], 0, d12p_x12_want_lr, why, sizeof(why));
         if (ok) {
            g_x12_left_color = d12p_x12_black;
            g_x12_right_color = d12p_x12_vi1;
            ok = d12p_x12_judge(idx, "vinst_mask", &t[2], 1, d12p_x12_want_lr, why, sizeof(why));
         }
      }
   }

   d12p_x12_finish("vinst_mask", ok, ok ? "" : why);
   d12p_x12_pass_destroy(&pass);
   for (unsigned i = 0; i < 3; i++)
      d12p_x12_target_destroy(&t[i]);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
}

/* query：一次遮挡查询包住两视图绘制，查询结果等于两层读回的四边形像素数之和。 */
static void
d12p_x12_vinst_query(unsigned idx, ID3D12Device *dev)
{
   const struct d12p_pso_dxil *vs = d12p_x12_find("x12_vinst_half_vs");
   const struct d12p_pso_dxil *ps = d12p_x12_find("x12_vinst_ps");
   static const D3D12_VIEW_INSTANCE_LOCATION loc[2] = { { 0, 0 }, { 0, 1 } };
   D3D12_VIEW_INSTANCING_DESC vi;
   D12P_X12_TARGET t;
   D12P_X12_PASS pass;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   D3D12_QUERY_HEAP_DESC qdesc;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   ID3D12QueryHeap *heap = NULL;
   ID3D12Resource *qbuf = NULL;
   const char *stage = "";
   char why[192] = "";
   HRESULT th, ph, qh = E_FAIL, qbh = E_FAIL, rs_hr = E_FAIL, pso_hr = E_FAIL, read_hr = E_FAIL;
   unsigned moved0 = 0, moved1 = 0, pixels = 0;
   unsigned long long occ = 0;
   int ok = 1;

   if (!d12p_x12_vinst_ready(idx, "vinst_query"))
      return;
   th = d12p_x12_target_create(dev, DXGI_FORMAT_R8G8B8A8_UNORM, 2, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                               D12P_X12_VIEW_RTV, 1, &t, &stage);
   ph = d12p_x12_pass_create(dev, &pass);
   if (d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps)) {
      d12p_gfx_fill_ia_rs(&ver);
      stage = "rs";
      rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
      if (SUCCEEDED(rs_hr) && rs != NULL) {
         memset(&vi, 0, sizeof(vi));
         vi.ViewInstanceCount = 2;
         vi.pViewInstanceLocations = loc;
         vi.Flags = D3D12_VIEW_INSTANCING_FLAG_NONE;
         stage = "pso";
         pso_hr = d12p_x12_pso_vinst(dev, rs, vs, ps, &vi, &pso);
      }
   }
   if (SUCCEEDED(pso_hr)) {
      stage = "heap";
      memset(&qdesc, 0, sizeof(qdesc));
      qdesc.Type = D3D12_QUERY_HEAP_TYPE_OCCLUSION;
      qdesc.Count = 1;
      qdesc.NodeMask = 0;
      qh = dev->lpVtbl->CreateQueryHeap(dev, &qdesc, &IID_ID3D12QueryHeap, (void **)&heap);
      if (SUCCEEDED(qh))
         qbh = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, 8, D3D12_RESOURCE_FLAG_NONE, &qbuf);
   }
   printf(D12P_X12_TAG " a%u test=vinst_query stage=setup target_hr=0x%08lx pass_hr=0x%08lx rs_hr=0x%08lx "
          "pso_hr=0x%08lx heap_hr=0x%08lx qbuf_hr=0x%08lx\n",
          idx, (unsigned long)th, (unsigned long)ph, (unsigned long)rs_hr, (unsigned long)pso_hr,
          (unsigned long)qh, (unsigned long)qbh);
   if (FAILED(th)) {
      ok = 0;
      snprintf(why, sizeof(why), "target hr=0x%08lx", (unsigned long)th);
   } else if (FAILED(ph)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_hr=0x%08lx", (unsigned long)ph);
   } else if (FAILED(rs_hr) || FAILED(pso_hr) || FAILED(qh) || FAILED(qbh)) {
      ok = 0;
      snprintf(why, sizeof(why), "rs_hr=0x%08lx pso_hr=0x%08lx heap_hr=0x%08lx qbuf_hr=0x%08lx",
               (unsigned long)rs_hr, (unsigned long)pso_hr, (unsigned long)qh, (unsigned long)qbh);
   } else if (ok) {
      ID3D12GraphicsCommandList *cl = pass.base.list;

      d12p_compute_transition(cl, t.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
      cl->lpVtbl->OMSetRenderTargets(cl, 1, &t.view, FALSE, NULL);
      cl->lpVtbl->ClearRenderTargetView(cl, t.view, d12p_x12_black_f, 0, NULL);
      cl->lpVtbl->SetGraphicsRootSignature(cl, rs);
      cl->lpVtbl->SetPipelineState(cl, pso);
      d12p_x12_vp_setup(cl, 1);
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      cl->lpVtbl->BeginQuery(cl, heap, D3D12_QUERY_TYPE_OCCLUSION, 0);
      cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);
      cl->lpVtbl->EndQuery(cl, heap, D3D12_QUERY_TYPE_OCCLUSION, 0);
      cl->lpVtbl->ResolveQueryData(cl, heap, D3D12_QUERY_TYPE_OCCLUSION, 0, 1, qbuf, 0);
      d12p_x12_copy(cl, &t, D3D12_RESOURCE_STATE_RENDER_TARGET);
      ok = d12p_x12_run(idx, "vinst_query", dev, &pass, why, sizeof(why));
      if (ok) {
         read_hr = d12p_x12_count_moved(&t, 0, 0, 0, D12P_DRAW_SIZE, D12P_DRAW_SIZE, &moved0);
         if (SUCCEEDED(read_hr))
            read_hr = d12p_x12_count_moved(&t, 1, 0, 0, D12P_DRAW_SIZE, D12P_DRAW_SIZE, &moved1);
      }
      if (ok && SUCCEEDED(read_hr)) {
         D3D12_RANGE all;
         void *p = NULL;

         all.Begin = 0;
         all.End = sizeof(UINT64);
         if (SUCCEEDED(qbuf->lpVtbl->Map(qbuf, 0, &all, &p)) && p != NULL) {
            memcpy(&occ, p, sizeof(occ));
            qbuf->lpVtbl->Unmap(qbuf, 0, NULL);
         } else {
            read_hr = E_FAIL;
         }
      }
      if (ok) {
         pixels = moved0 + moved1;
         printf(D12P_X12_TAG " a%u test=vinst_query stage=read read_hr=0x%08lx layer0=%u layer1=%u pixels=%u occ=%llu\n",
                idx, (unsigned long)read_hr, moved0, moved1, pixels, occ);
         if (FAILED(read_hr)) {
            ok = 0;
            snprintf(why, sizeof(why), "read_hr=0x%08lx", (unsigned long)read_hr);
         } else if (occ != (unsigned long long)pixels) {
            ok = 0;
            snprintf(why, sizeof(why), "occ=%llu pixels=%u", occ, pixels);
         }
      }
   }

   d12p_x12_finish("vinst_query", ok, ok ? "" : why);
   d12p_x12_pass_destroy(&pass);
   d12p_x12_target_destroy(&t);
   if (qbuf != NULL)
      qbuf->lpVtbl->Release(qbuf);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
}

/* sysval0：ViewInstanceCount=0（不启用视图实例化）的管线状态，像素着色器输出
 * SV_ViewID：整张读到视图号 0（R 为 0，G 与 B 为 0.5）。 */
static void
d12p_x12_vinst_sysval0(unsigned idx, ID3D12Device *dev)
{
   static const unsigned char want0[4] = { 0, 128, 128, 255 };
   const struct d12p_pso_dxil *vs = d12p_x12_find("x12_quad_vs");
   const struct d12p_pso_dxil *ps = d12p_x12_find("x12_viewid_ps");
   D12P_X12_TARGET t;
   D12P_X12_PASS pass;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   const char *stage = "";
   char why[192] = "";
   HRESULT th, ph, rs_hr = E_FAIL, pso_hr = E_FAIL;
   int ok = 1;

   if (!d12p_x12_vinst_ready(idx, "vinst_sysval0"))
      return;
   th = d12p_x12_target_create(dev, DXGI_FORMAT_R8G8B8A8_UNORM, 1, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                               D12P_X12_VIEW_RTV, 1, &t, &stage);
   ph = d12p_x12_pass_create(dev, &pass);
   if (d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps)) {
      d12p_gfx_fill_ia_rs(&ver);
      stage = "rs";
      rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
      if (SUCCEEDED(rs_hr) && rs != NULL) {
         stage = "pso";
         pso_hr = d12p_draw_pso_create(dev, rs, vs, ps, D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
                                       D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED, NULL, NULL, NULL,
                                       DXGI_FORMAT_UNKNOWN, &pso);
         if (SUCCEEDED(pso_hr) && pso == NULL)
            pso_hr = E_FAIL;
      }
   }
   printf(D12P_X12_TAG " a%u test=vinst_sysval0 stage=setup target_hr=0x%08lx pass_hr=0x%08lx rs_hr=0x%08lx "
          "pso_hr=0x%08lx\n",
          idx, (unsigned long)th, (unsigned long)ph, (unsigned long)rs_hr, (unsigned long)pso_hr);
   if (FAILED(th)) {
      ok = 0;
      snprintf(why, sizeof(why), "target hr=0x%08lx", (unsigned long)th);
   } else if (FAILED(ph)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_hr=0x%08lx", (unsigned long)ph);
   } else if (FAILED(rs_hr) || FAILED(pso_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "rs_hr=0x%08lx pso_hr=0x%08lx", (unsigned long)rs_hr, (unsigned long)pso_hr);
   } else if (ok) {
      ID3D12GraphicsCommandList *cl = pass.base.list;

      d12p_compute_transition(cl, t.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
      cl->lpVtbl->OMSetRenderTargets(cl, 1, &t.view, FALSE, NULL);
      cl->lpVtbl->ClearRenderTargetView(cl, t.view, d12p_x12_black_f, 0, NULL);
      cl->lpVtbl->SetGraphicsRootSignature(cl, rs);
      cl->lpVtbl->SetPipelineState(cl, pso);
      d12p_x12_vp_setup(cl, 1);
      cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);
      d12p_x12_copy(cl, &t, D3D12_RESOURCE_STATE_RENDER_TARGET);
      ok = d12p_x12_run(idx, "vinst_sysval0", dev, &pass, why, sizeof(why));
      if (ok) {
         g_x12_all_color = want0;
         ok = d12p_x12_judge(idx, "vinst_sysval0", &t, 0, d12p_x12_want_all, why, sizeof(why));
      }
   }

   d12p_x12_finish("vinst_sysval0", ok, ok ? "" : why);
   d12p_x12_pass_destroy(&pass);
   d12p_x12_target_destroy(&t);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
}

/* 本驱动按逐视图循环绘制的三类管线状态（带几何段、带外壳与域段、同一层号用两次）
 * 的共同做法：两层数组目标清黑，按给出的各段与两个视图位置建管线状态，vp_count 个
 * 视口（1 为整张，2 为左半与右半），画 6 个顶点（tess 为真时是两个 3 控制点补丁），
 * 再逐层判左右两半：want[层][0] 是左半、want[层][1] 是右半的颜色。画面是一次性的
 * 离屏绘制，不上屏。 */
static void
d12p_x12_vinst_per_view(unsigned idx, ID3D12Device *dev, const char *test, const char *vs_name,
                        const char *hs_name, const char *ds_name, const char *gs_name,
                        const D3D12_VIEW_INSTANCE_LOCATION *loc, unsigned vp_count,
                        const unsigned char *const want[2][2])
{
   const struct d12p_pso_dxil *vs = d12p_x12_find(vs_name);
   const struct d12p_pso_dxil *hs = hs_name != NULL ? d12p_x12_find(hs_name) : NULL;
   const struct d12p_pso_dxil *ds = ds_name != NULL ? d12p_x12_find(ds_name) : NULL;
   const struct d12p_pso_dxil *gs = gs_name != NULL ? d12p_x12_find(gs_name) : NULL;
   const struct d12p_pso_dxil *ps = d12p_x12_find("x12_vinst_ps");
   const int tess = hs_name != NULL;
   D3D12_VIEW_INSTANCING_DESC vi;
   D12P_X12_TARGET t;
   D12P_X12_PASS pass;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   const char *stage = "";
   char why[192] = "";
   HRESULT th, ph, rs_hr = E_FAIL, pso_hr = E_FAIL;
   unsigned layer;
   int ok = 1;

   if (!d12p_x12_vinst_ready(idx, test))
      return;
   th = d12p_x12_target_create(dev, DXGI_FORMAT_R8G8B8A8_UNORM, 2, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                               D12P_X12_VIEW_RTV, 1, &t, &stage);
   ph = d12p_x12_pass_create(dev, &pass);
   if (d12p_pso_container_ok(vs) && d12p_pso_container_ok(ps) && (hs_name == NULL || d12p_pso_container_ok(hs)) &&
       (ds_name == NULL || d12p_pso_container_ok(ds)) && (gs_name == NULL || d12p_pso_container_ok(gs))) {
      d12p_gfx_fill_ia_rs(&ver);
      stage = "rs";
      rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
      if (SUCCEEDED(rs_hr) && rs != NULL) {
         memset(&vi, 0, sizeof(vi));
         vi.ViewInstanceCount = 2;
         vi.pViewInstanceLocations = loc;
         vi.Flags = D3D12_VIEW_INSTANCING_FLAG_NONE;
         stage = "pso";
         pso_hr = d12p_x12_pso_vinst_stages(dev, rs, vs, hs, ds, gs, ps,
                                            tess ? D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH
                                                 : D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
                                            &vi, &pso);
      }
   }
   printf(D12P_X12_TAG " a%u test=%s stage=setup target_hr=0x%08lx pass_hr=0x%08lx rs_hr=0x%08lx pso_hr=0x%08lx "
          "loc=(%u,%u),(%u,%u) vp=%u\n",
          idx, test, (unsigned long)th, (unsigned long)ph, (unsigned long)rs_hr, (unsigned long)pso_hr,
          loc[0].ViewportArrayIndex, loc[0].RenderTargetArrayIndex, loc[1].ViewportArrayIndex,
          loc[1].RenderTargetArrayIndex, vp_count);
   if (FAILED(th)) {
      ok = 0;
      snprintf(why, sizeof(why), "target hr=0x%08lx", (unsigned long)th);
   } else if (FAILED(ph)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_hr=0x%08lx", (unsigned long)ph);
   } else if (FAILED(rs_hr) || FAILED(pso_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "rs_hr=0x%08lx pso_hr=0x%08lx", (unsigned long)rs_hr, (unsigned long)pso_hr);
   } else {
      ID3D12GraphicsCommandList *cl = pass.base.list;

      d12p_compute_transition(cl, t.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
      cl->lpVtbl->OMSetRenderTargets(cl, 1, &t.view, FALSE, NULL);
      cl->lpVtbl->ClearRenderTargetView(cl, t.view, d12p_x12_black_f, 0, NULL);
      cl->lpVtbl->SetGraphicsRootSignature(cl, rs);
      cl->lpVtbl->SetPipelineState(cl, pso);
      d12p_x12_vp_setup(cl, vp_count);
      cl->lpVtbl->IASetPrimitiveTopology(cl, tess ? D3D_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST
                                                  : D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);
      d12p_x12_copy(cl, &t, D3D12_RESOURCE_STATE_RENDER_TARGET);
      ok = d12p_x12_run(idx, test, dev, &pass, why, sizeof(why));
      for (layer = 0; ok && layer < 2u; layer++) {
         g_x12_left_color = want[layer][0];
         g_x12_right_color = want[layer][1];
         ok = d12p_x12_judge(idx, test, &t, layer, d12p_x12_want_lr, why, sizeof(why));
      }
   }

   d12p_x12_finish(test, ok, ok ? "" : why);
   d12p_x12_pass_destroy(&pass);
   d12p_x12_target_destroy(&t);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
}

/* gs：带几何段，位置 (0,0) 与 (0,1)；几何着色器按 SV_ViewID 把整张的三角形放进左半
 * 或右半。第 0 层左半是视图 0 的颜色，第 1 层右半是视图 1 的颜色，其余为黑。 */
static void
d12p_x12_vinst_gs(unsigned idx, ID3D12Device *dev)
{
   static const D3D12_VIEW_INSTANCE_LOCATION loc[2] = { { 0, 0 }, { 0, 1 } };
   const unsigned char *const want[2][2] = {
      { d12p_x12_vi0, d12p_x12_black },
      { d12p_x12_black, d12p_x12_vi1 },
   };

   d12p_x12_vinst_per_view(idx, dev, "vinst_gs", "x12_vinst_full_vs", NULL, NULL, "x12_vinst_gs", loc, 1, want);
}

/* tess：带外壳与域段，位置 (0,0) 与 (0,1)；域着色器按 SV_ViewID 把整张的两个补丁放进
 * 左半或右半。期望与 vinst_gs 相同。 */
static void
d12p_x12_vinst_tess(unsigned idx, ID3D12Device *dev)
{
   static const D3D12_VIEW_INSTANCE_LOCATION loc[2] = { { 0, 0 }, { 0, 1 } };
   const unsigned char *const want[2][2] = {
      { d12p_x12_vi0, d12p_x12_black },
      { d12p_x12_black, d12p_x12_vi1 },
   };

   d12p_x12_vinst_per_view(idx, dev, "vinst_tess", "x12_vinst_cp_vs", "x12_vinst_hs", "x12_vinst_ds", NULL, loc, 1,
                           want);
}

/* samelayer：两个视图同在第 0 层，位置 (0,0) 与 (1,0)，两个视口（左半与右半），顶点
 * 着色器画整张。第 0 层左半是视图 0 的颜色、右半是视图 1 的颜色，第 1 层全黑。 */
static void
d12p_x12_vinst_samelayer(unsigned idx, ID3D12Device *dev)
{
   static const D3D12_VIEW_INSTANCE_LOCATION loc[2] = { { 0, 0 }, { 1, 0 } };
   const unsigned char *const want[2][2] = {
      { d12p_x12_vi0, d12p_x12_vi1 },
      { d12p_x12_black, d12p_x12_black },
   };

   d12p_x12_vinst_per_view(idx, dev, "vinst_samelayer", "x12_vinst_full_vs", NULL, NULL, NULL, loc, 2, want);
}

static const D12P_SUBTEST d12p_x12_tests[] = {
   { "rpass_clear", d12p_x12_rpass_clear, NULL },
   { "rpass_clear_draw", d12p_x12_rpass_clear_draw, NULL },
   { "rpass_preserve", d12p_x12_rpass_preserve, NULL },
   { "rpass_discard", d12p_x12_rpass_discard, NULL },
   { "rpass_ds", d12p_x12_rpass_ds, NULL },
   { "rpass_resolve", d12p_x12_rpass_resolve, NULL },
   { "rpass_resolve_rect", d12p_x12_rpass_resolve_rect, NULL },
   { "rpass_suspend", d12p_x12_rpass_suspend, NULL },
   { "opt_stencil_fb", d12p_x12_opt_stencil_fb, NULL },
   { "opt_depth_bias", d12p_x12_opt_depth_bias, NULL },
   { "opt_strip_cut", d12p_x12_opt_strip_cut, NULL },
   { "vinst_two", d12p_x12_vinst_two, NULL },
   { "vinst_vp", d12p_x12_vinst_vp, NULL },
   { "vinst_mask", d12p_x12_vinst_mask, NULL },
   { "vinst_query", d12p_x12_vinst_query, NULL },
   { "vinst_sysval0", d12p_x12_vinst_sysval0, NULL },
   { "vinst_gs", d12p_x12_vinst_gs, NULL },
   { "vinst_tess", d12p_x12_vinst_tess, NULL },
   { "vinst_samelayer", d12p_x12_vinst_samelayer, NULL },
   { "opt_bundle", d12p_x12_opt_bundle, NULL },
};
static const D12P_GROUP d12p_x12_group = {
   d12p_x12_tests, (unsigned)(sizeof(d12p_x12_tests) / sizeof(d12p_x12_tests[0])), d12p_x12_gate,
};

#endif
