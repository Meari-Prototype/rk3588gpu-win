/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_fl.h
 *
 * 功能等级与图形管线状态的查询探针。由 d3d12probe.c 在图形组之后包含。
 * 不建窗口、不创建渲染目标资源、不绘制，也不提交 GPU 命令。
 * 能力查询仅记录；D12P_FL_EXPECT 指定最高等级的期望值。
 * 期望等级不低于 11_1 时，管线状态必须创建成功；WARP 未指定期望时也核对创建结果。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-TEST-PGFX
 */
#ifndef D12PROBE_FL_H
#define D12PROBE_FL_H

#include "d3d12probe_fl_dxil.h"

static const D3D_FEATURE_LEVEL d12p_fl_levels[] = {
   D3D_FEATURE_LEVEL_1_0_CORE, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_11_1,
   D3D_FEATURE_LEVEL_12_0, D3D_FEATURE_LEVEL_12_1,
};

/* 未指定期望的查询输出 SKIP，避免将记录行计为通过。 */
static void
d12p_fl_record(const char *test, unsigned idx)
{
   d12p_test_skip(test, idx, "record_only");
}

static int
d12p_fl_expect(unsigned *expected, int *given)
{
   char value[64], *end = NULL;
   const DWORD n = GetEnvironmentVariableA("D12P_FL_EXPECT", value, (DWORD)sizeof(value));

   *expected = 0;
   *given = n != 0;
   if (!*given)
      return 1;
   if (n < sizeof(value) && value[0] != '-' && value[0] != '+') {
      const unsigned long v = strtoul(value, &end, 0);
      if (end != value && *end == '\0') {
         for (unsigned i = 0; i < (unsigned)(sizeof(d12p_fl_levels) / sizeof(d12p_fl_levels[0])); i++) {
            if (v == (unsigned long)d12p_fl_levels[i]) {
               *expected = (unsigned)v;
               return 1;
            }
         }
      }
   }
   d12p_test("fl_expect", 0, "D12P_FL_EXPECT must be 0x1000, 0xb000, 0xb100, 0xc000 or 0xc100");
   return 0;
}

static void
d12p_fl_query_levels(unsigned idx, ID3D12Device *dev, unsigned expected, int given)
{
   D3D12_FEATURE_DATA_FEATURE_LEVELS levels;
   HRESULT hr;
   char why[192];

   for (unsigned i = 0; i < (unsigned)(sizeof(d12p_fl_levels) / sizeof(d12p_fl_levels[0])); i++) {
      memset(&levels, 0, sizeof(levels));
      levels.NumFeatureLevels = 1;
      levels.pFeatureLevelsRequested = &d12p_fl_levels[i];
      hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_FEATURE_LEVELS, &levels, sizeof(levels));
      printf("D12P-FL a%u test=fl_levels requested=0x%x hr=0x%08lx max=0x%x\n", idx,
             (unsigned)d12p_fl_levels[i], (unsigned long)hr, (unsigned)levels.MaxSupportedFeatureLevel);
   }
   memset(&levels, 0, sizeof(levels));
   levels.NumFeatureLevels = (UINT)(sizeof(d12p_fl_levels) / sizeof(d12p_fl_levels[0]));
   levels.pFeatureLevelsRequested = d12p_fl_levels;
   hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_FEATURE_LEVELS, &levels, sizeof(levels));
   printf("D12P-FL max=0x%x a%u test=fl_levels hr=0x%08lx\n", (unsigned)levels.MaxSupportedFeatureLevel,
          idx, (unsigned long)hr);
   if (given) {
      snprintf(why, sizeof(why), "a%u hr=0x%08lx expected=0x%x have=0x%x", idx, (unsigned long)hr,
               expected, (unsigned)levels.MaxSupportedFeatureLevel);
      d12p_test("fl_levels", hr == S_OK && (unsigned)levels.MaxSupportedFeatureLevel == expected, why);
   } else {
      d12p_fl_record("fl_levels", idx);
   }
}

static void
d12p_fl_options(unsigned idx, ID3D12Device *dev)
{
   D3D12_FEATURE_DATA_D3D12_OPTIONS options;
   D3D12_FEATURE_DATA_D3D12_OPTIONS19 options19;
   HRESULT hr;

   memset(&options, 0, sizeof(options));
   hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS, &options, sizeof(options));
   printf("D12P-FL a%u test=fl_options feature=OPTIONS hr=0x%08lx", idx, (unsigned long)hr);
   if (hr == S_OK)
      printf(" OutputMergerLogicOp=%u ResourceBindingTier=%u TiledResourcesTier=%u"
             " TypedUAVLoadAdditionalFormats=%u ROVsSupported=%u ConservativeRasterizationTier=%u"
             " PSSpecifiedStencilRefSupported=%u", (unsigned)options.OutputMergerLogicOp,
             (unsigned)options.ResourceBindingTier, (unsigned)options.TiledResourcesTier,
             (unsigned)options.TypedUAVLoadAdditionalFormats, (unsigned)options.ROVsSupported,
             (unsigned)options.ConservativeRasterizationTier, (unsigned)options.PSSpecifiedStencilRefSupported);
   printf("\n");
   memset(&options19, 0, sizeof(options19));
   hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS19, &options19, sizeof(options19));
   printf("D12P-FL a%u test=fl_options feature=OPTIONS19 hr=0x%08lx", idx, (unsigned long)hr);
   if (hr == S_OK)
      printf(" SupportedSampleCountsWithNoOutputs=0x%x", options19.SupportedSampleCountsWithNoOutputs);
   printf("\n");
   d12p_fl_record("fl_options", idx);
}

static void
d12p_fl_formats(unsigned idx, ID3D12Device *dev, const char *test, const unsigned *formats,
                unsigned n, D3D12_FORMAT_SUPPORT2 bit, const char *field)
{
   unsigned count = 0, errors = 0;

   for (unsigned i = 0; i < n; i++) {
      D3D12_FEATURE_DATA_FORMAT_SUPPORT support;
      memset(&support, 0, sizeof(support));
      support.Format = (DXGI_FORMAT)formats[i];
      const HRESULT hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_FORMAT_SUPPORT,
                                                         &support, sizeof(support));
      printf("D12P-FL a%u test=%s format=%u hr=0x%08lx", idx, test, formats[i], (unsigned long)hr);
      if (hr == S_OK) {
         const unsigned set = (support.Support2 & bit) != 0;
         count += set;
         printf(" Support2=0x%x %s=%u", (unsigned)support.Support2, field, set);
      } else {
         errors++;
      }
      printf("\n");
   }
   printf("D12P-FL a%u test=%s count=%u/%u query_errors=%u\n", idx, test, count, n, errors);
   d12p_fl_record(test, idx);
}

/* 管线创建可能移除设备。重建设备后再测下一项，使后一项的 hr 反映它自己的参数。 */
static int
d12p_fl_ensure_device(PfnD3D12CreateDevice create12, unsigned idx, unsigned level,
                       ID3D12Device **dev, const char *test)
{
   const HRESULT removed = *dev != NULL ? (*dev)->lpVtbl->GetDeviceRemovedReason(*dev) : E_FAIL;
   D12P_DLLNOTES notes;
   char why[192];

   if (removed == S_OK)
      return 1;
   if (*dev != NULL)
      (*dev)->lpVtbl->Release(*dev);
   *dev = NULL;
   const HRESULT hr = d12p_create12(create12, (IUnknown *)g_ad[idx - 1u].dxgi, level, &notes, dev, NULL);
   printf("D12P-FL a%u test=%s stage=renew_device requested=0x%x previous_removed=0x%08lx hr=0x%08lx\n",
          idx, test, level, (unsigned long)removed, (unsigned long)hr);
   if (hr == S_OK && *dev != NULL)
      return 1;
   snprintf(why, sizeof(why), "a%u stage=renew_device requested=0x%x hr=0x%08lx", idx, level, (unsigned long)hr);
   d12p_test(test, 0, why);
   return 0;
}

/* 每份管线使用独立根签名。无附件管线仍含像素阶段的 UAV 写入，避免空像素阶段绕过校验。 */
static void
d12p_fl_pso(PfnD3D12CreateDevice create12, unsigned idx, unsigned level, ID3D12Device **device,
             const char *test, unsigned forced, unsigned samples, int no_outputs, int logic_op, int judge)
{
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   D3D12_ROOT_PARAMETER param;
   D3D12_DESCRIPTOR_RANGE range;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   ID3D12Device *dev;
   const char *stage = "rs";
   const DXGI_FORMAT format = logic_op ? DXGI_FORMAT_R8G8B8A8_UINT : DXGI_FORMAT_R8G8B8A8_UNORM;
   D3D12_BLEND_DESC blend;
   D3D12_RASTERIZER_DESC rast;
   D3D12_DEPTH_STENCIL_DESC ds;
   D12P_GFX_DESC desc;
   HRESULT hr;
   char why[192];

   if (!d12p_fl_ensure_device(create12, idx, level, device, test))
      return;
   dev = *device;
   d12p_pso_fill_empty(&ver);
   if (no_outputs) {
      memset(&range, 0, sizeof(range));
      range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
      range.NumDescriptors = 1;
      memset(&param, 0, sizeof(param));
      param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
      param.DescriptorTable.NumDescriptorRanges = 1;
      param.DescriptorTable.pDescriptorRanges = &range;
      param.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
      memset(&ver, 0, sizeof(ver));
      ver.Version = D3D_ROOT_SIGNATURE_VERSION_1_0;
      ver.Desc_1_0.NumParameters = 1;
      ver.Desc_1_0.pParameters = &param;
   }
   hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
   printf("D12P-FL a%u test=%s stage=%s hr=0x%08lx\n", idx, test, stage, (unsigned long)hr);
   if (hr != S_OK || rs == NULL) {
      snprintf(why, sizeof(why), "a%u stage=%s hr=0x%08lx object=%s", idx, stage,
               (unsigned long)hr, rs != NULL ? "present" : "null");
      d12p_test(test, 0, why);
      if (rs != NULL)
         rs->lpVtbl->Release(rs);
      return;
   }
   d12p_gfx_default_blend(&blend);
   blend.RenderTarget[0].LogicOpEnable = logic_op ? TRUE : FALSE;
   blend.RenderTarget[0].LogicOp = logic_op ? D3D12_LOGIC_OP_XOR : D3D12_LOGIC_OP_NOOP;
   d12p_gfx_default_rasterizer(&rast);
   rast.ForcedSampleCount = forced;
   d12p_gfx_default_depth_stencil(&ds);
   ds.DepthEnable = FALSE;
   ds.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
   memset(&desc, 0, sizeof(desc));
   desc.vs = d12p_gfx_find("gfx_internal_vs");
   desc.ps = no_outputs ? &d12p_fl_dxil_table[1]
             : logic_op ? &d12p_fl_dxil_table[0] : d12p_gfx_find("gfx_color_ps");
   desc.blend = &blend;
   desc.rast = &rast;
   desc.ds = &ds;
   desc.sample_mask = UINT_MAX;
   desc.topo = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
   desc.nrt = no_outputs ? 0u : 1u;
   desc.rtv = &format;
   desc.sample_count = samples;
   printf("D12P-FL a%u test=%s stage=desc ForcedSampleCount=%u SampleDesc.Count=%u"
          " NumRenderTargets=%u RTVFormat=%u DSVFormat=%u DepthEnable=0 StencilEnable=0"
          " MultisampleEnable=0 LogicOpEnable=%u LogicOp=%u SampleMask=0x%x\n", idx, test,
          forced, samples, desc.nrt, no_outputs ? 0u : (unsigned)format, (unsigned)desc.dsv,
          (unsigned)blend.RenderTarget[0].LogicOpEnable, (unsigned)blend.RenderTarget[0].LogicOp,
          desc.sample_mask);
   hr = d12p_gfx_create(dev, rs, &desc, &pso);
   const HRESULT removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   printf("D12P-FL a%u test=%s stage=pso hr=0x%08lx object=%s removed=0x%08lx\n", idx, test,
          (unsigned long)hr, pso != NULL ? "present" : "null", (unsigned long)removed);
   if (judge) {
      snprintf(why, sizeof(why), "a%u hr=0x%08lx object=%s removed=0x%08lx", idx,
               (unsigned long)hr, pso != NULL ? "present" : "null", (unsigned long)removed);
      d12p_test(test, hr == S_OK && pso != NULL && removed == S_OK, why);
   } else {
      d12p_fl_record(test, idx);
   }
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   rs->lpVtbl->Release(rs);
}

/* ---- 绘制子测试 ------------------------------------------------------------
 *
 * 六类绘制子测试、共 16 项，全部离屏；不开窗口、不调 Present、不建交换链。
 *   fl_logicop        16x16 的 R8G8B8A8_UINT 渲染目标清成 0x5A，盖满视口的三角形输出
 *                     0xFF，按 XOR、AND、OR 各一遍，每个分量应为 0xA5、0x5A、0xFF。
 *   tir_cov_<N>       16x16 的单采样 R32_UINT 渲染目标、ForcedSampleCount=N，画两块斜边
 *                     穿过像素的三角形（几何与 D3D11 探针的 tir_cov 相同），像素着色器
 *                     输出 countbits(SV_Coverage)；全覆盖像素的期望值是 N。
 *   fsc1_msaa         16x16 的 4 倍采样 R8G8B8A8_UNORM 渲染目标、ForcedSampleCount=1，
 *                     SampleMask 取 0x1 与 0xF 各一遍；绘制之后由计算着色器按采样读出
 *                     4 个采样（D3D12 的拷贝取不出单个采样），每个采样记一位。
 *                     SampleMask=0x1 时只有 0 号采样被写。
 *   uavonly_fsc_<N>   不绑渲染目标与深度模板，像素着色器把 countbits(SV_Coverage) 写到
 *                     16x16 的 R32_UINT 可读写纹理；N 取 0、1、4、8、16，全覆盖纹素的
 *                     期望是 max(N, 1)。
 *   noout_samples_<N> 与上一项相同，但 ForcedSampleCount=0、SampleDesc.Count=N，全覆盖
 *                     纹素的期望是 N。N 不在 1082 的 SupportedSampleCountsWithNoOutputs
 *                     里时打 SKIP：运行时在建管线状态之前就按这个回答拒绝，画不到。
 *   fsc_sampleinfo_<N> 不绑渲染目标与深度模板、ForcedSampleCount=N（4、8、16），盖满视口
 *                     的三角形，像素着色器把 GetRenderTargetSampleCount() 与
 *                     GetRenderTargetSamplePosition(1) 写到 16x16 的 R32_UINT 可读写纹理
 *                     （按列号余 3 分三类）。期望与 WARP 相同：两个查询按 SampleDesc.Count
 *                     （这里为 1）回答，采样数 1，1 号采样位置 (0, 0)，不按强制采样数。
 *
 * 每一项都在 WARP 参照设备上跑同一个场景，逐像素比对两次读回的值。比对本驱动与 WARP
 * 的结果，不依赖本驱动的采样位置表，也不依赖规范里未定义的取整。比对之外另核对两侧的
 * 全覆盖像素的值：两侧都忽略强制采样数时这一条失败。失败时打印第一个不同的像素坐标、
 * 本驱动值与 WARP 值。
 *
 * 绘制子测试总判定，不跟随查询子测试的 record_only 模式：查询子测试要用 D12P_FL_EXPECT
 * 说明期望的等级才能判，绘制子测试只比本驱动与 WARP，开发板上不设开关也能判。
 * 绘制的设备与查询子测试分开建，按适配器能建的最高图形等级建（11_1 优先，建不成退
 * 11_0）：强制采样数 16 与强制采样数 1 配多重采样目标都要 11_1 的设备。绘制设备被移除
 * 不影响已出的查询结果。
 */

/* 绘制子测试的渲染目标边长与像素数；每一项都读回 16x16 个 32 位值 */
#define D12P_FL_SIZE 16u
#define D12P_FL_PIXELS (D12P_FL_SIZE * D12P_FL_SIZE)
/* 强制采样数 1 配多重采样目标用的采样数 */
#define D12P_FL_MSAA 4u

/* 一项绘制在一边设备上运行的结果，用于打明细行 */
typedef struct D12P_FL_REC {
   const char *stage; /* 失败的一步；全部成功为 "ok" */
   HRESULT setup_hr;
   HRESULT close_hr;
   DWORD wait;
   HRESULT read_hr;
   HRESULT removed;
} D12P_FL_REC;

/* 一边设备的名字：明细行写 driver 或 warp */
typedef struct D12P_FL_SIDE {
   unsigned idx;
   const char *test;
   const char *name;
} D12P_FL_SIDE;

static const struct d12p_pso_dxil *
d12p_fl_find(const char *name)
{
   for (unsigned i = 0; i < d12p_fl_dxil_count; i++) {
      if (strcmp(d12p_fl_dxil_table[i].name, name) == 0)
         return &d12p_fl_dxil_table[i];
   }
   return NULL;
}

/* 一张 16x16 的离屏纹理、它的拷贝布局与回读缓冲。读回的字按像素排，每像素一个 32 位
 * 值：R32_UINT 是那个整数，R8G8B8A8 是四个分量按小端拼成的值。 */
typedef struct D12P_FL_TEX {
   ID3D12Resource *tex;
   D3D12_RESOURCE_DESC desc;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp;
   UINT rows;
   UINT64 total;
   ID3D12Resource *rb;
} D12P_FL_TEX;

static void
d12p_fl_tex_close(D12P_FL_TEX *t)
{
   if (t->rb != NULL)
      t->rb->lpVtbl->Release(t->rb);
   if (t->tex != NULL)
      t->tex->lpVtbl->Release(t->tex);
   memset(t, 0, sizeof(*t));
}

/* 建纹理；readback 不为 0 时再按它的描述取拷贝布局并建回读缓冲。纹理从 COMMON 开始。
 * 多重采样的纹理不能被拷贝，调用方传 0：D3D12 不许把 4 倍采样的资源直接拷出来。 */
static HRESULT
d12p_fl_tex_open(ID3D12Device *dev, DXGI_FORMAT format, unsigned samples, D3D12_RESOURCE_FLAGS flags,
                 int readback, D12P_FL_TEX *t)
{
   HRESULT hr;

   memset(t, 0, sizeof(*t));
   d12p_tex_texture_desc(&t->desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, D12P_FL_SIZE, D12P_FL_SIZE, 1, 1,
                         format, samples, flags);
   hr = d12p_tex_committed(dev, &t->desc, &t->tex);
   if (FAILED(hr) || t->tex == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   if (!readback)
      return S_OK;
   dev->lpVtbl->GetCopyableFootprints(dev, &t->desc, 0, 1, 0, &t->fp, &t->rows, NULL, &t->total);
   if (t->total == 0 || t->rows == 0)
      return E_FAIL;
   hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, t->total, D3D12_RESOURCE_FLAG_NONE, &t->rb);
   return (FAILED(hr) || t->rb == NULL) ? (FAILED(hr) ? hr : E_FAIL) : S_OK;
}

/* 纹理转到 COPY_SOURCE 并拷进回读缓冲的首个子资源。before 是它当前的状态。 */
static void
d12p_fl_tex_copy(ID3D12GraphicsCommandList *cl, const D12P_FL_TEX *t, D3D12_RESOURCE_STATES before)
{
   D3D12_TEXTURE_COPY_LOCATION dst, src;

   d12p_compute_transition(cl, t->tex, before, D3D12_RESOURCE_STATE_COPY_SOURCE);
   memset(&dst, 0, sizeof(dst));
   dst.pResource = t->rb;
   dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
   dst.PlacedFootprint = t->fp;
   memset(&src, 0, sizeof(src));
   src.pResource = t->tex;
   src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
   src.SubresourceIndex = 0;
   cl->lpVtbl->CopyTextureRegion(cl, &dst, 0, 0, 0, &src, NULL);
}

/* 映射回读缓冲，取出 16x16 个 32 位值；行间按行间距跳过填充。 */
static HRESULT
d12p_fl_tex_read(const D12P_FL_TEX *t, unsigned *words)
{
   D3D12_RANGE all;
   void *p = NULL;
   HRESULT hr;

   all.Begin = 0;
   all.End = (SIZE_T)t->total;
   hr = t->rb->lpVtbl->Map(t->rb, 0, &all, &p);
   if (FAILED(hr) || p == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   for (unsigned y = 0; y < D12P_FL_SIZE; y++) {
      const unsigned char *row = (const unsigned char *)p + (SIZE_T)t->fp.Offset +
                                 (SIZE_T)y * t->fp.Footprint.RowPitch;

      for (unsigned x = 0; x < D12P_FL_SIZE; x++)
         memcpy(&words[y * D12P_FL_SIZE + x], row + (SIZE_T)x * 4u, 4u);
   }
   t->rb->lpVtbl->Unmap(t->rb, 0, NULL);
   return S_OK;
}

/* 关闭列表、执行加等待、读回 16x16 个 32 位值。各步的结果写进 rec。 */
static void
d12p_fl_finish(ID3D12Device *dev, D12P_DRAW_PASS *pass, const D12P_FL_TEX *t, unsigned *words,
               D12P_FL_REC *rec)
{
   D12P_CMD_RUN exec;

   rec->close_hr = pass->list->lpVtbl->Close(pass->list);
   memset(&exec, 0, sizeof(exec));
   exec.wait = WAIT_FAILED;
   d12p_cmd_execute_wait(dev, pass->queue, pass->list, &exec);
   rec->wait = exec.wait;
   if (SUCCEEDED(rec->close_hr) && exec.wait == WAIT_OBJECT_0)
      rec->read_hr = d12p_fl_tex_read(t, words);
   rec->removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   if (FAILED(rec->close_hr))
      rec->stage = "close";
   else if (exec.wait != WAIT_OBJECT_0)
      rec->stage = "run";
   else if (FAILED(rec->read_hr))
      rec->stage = "read";
   else if (rec->removed != S_OK)
      rec->stage = "removed";
}

/* 明细行：一边设备、一项绘制的各步结果与管线状态的关键取值 */
static void
d12p_fl_rec_line(const D12P_FL_SIDE *side, const D12P_FL_REC *rec, unsigned forced, unsigned samples,
                 unsigned nrt, unsigned mask)
{
   printf("D12P-FL a%u test=%s side=%s stage=%s setup_hr=0x%08lx close_hr=0x%08lx wait=%lu"
          " read_hr=0x%08lx removed=0x%08lx ForcedSampleCount=%u SampleDesc.Count=%u"
          " NumRenderTargets=%u SampleMask=0x%x\n",
          side->idx, side->test, side->name, rec->stage, (unsigned long)rec->setup_hr,
          (unsigned long)rec->close_hr, (unsigned long)rec->wait, (unsigned long)rec->read_hr,
          (unsigned long)rec->removed, forced, samples, nrt, mask);
}

/* 视口与裁剪框：整张 16x16 */
static void
d12p_fl_viewport(ID3D12GraphicsCommandList *cl)
{
   D3D12_VIEWPORT vp;
   D3D12_RECT sc;

   memset(&vp, 0, sizeof(vp));
   vp.Width = (float)D12P_FL_SIZE;
   vp.Height = (float)D12P_FL_SIZE;
   vp.MaxDepth = 1.0f;
   sc.left = 0;
   sc.top = 0;
   sc.right = (LONG)D12P_FL_SIZE;
   sc.bottom = (LONG)D12P_FL_SIZE;
   cl->lpVtbl->RSSetViewports(cl, 1, &vp);
   cl->lpVtbl->RSSetScissorRects(cl, 1, &sc);
}

/* 空根签名（1.2 版、0 个参数），与查询子测试建管线状态用的相同 */
static HRESULT
d12p_fl_rs_empty(ID3D12Device *dev, ID3D12RootSignature **rs)
{
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   const char *stage = "rs";

   d12p_pso_fill_empty(&ver);
   return d12p_pso_open_rs(dev, &ver, rs, &stage);
}

/* 一个描述符表的根签名：表里一个 u0 的 UAV（像素着色器写可读写资源）。 */
static HRESULT
d12p_fl_rs_uav(ID3D12Device *dev, ID3D12RootSignature **rs)
{
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   D3D12_ROOT_PARAMETER param;
   D3D12_DESCRIPTOR_RANGE range;
   const char *stage = "rs";

   memset(&range, 0, sizeof(range));
   range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
   range.NumDescriptors = 1;
   range.BaseShaderRegister = 0;
   memset(&param, 0, sizeof(param));
   param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
   param.DescriptorTable.NumDescriptorRanges = 1;
   param.DescriptorTable.pDescriptorRanges = &range;
   param.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
   memset(&ver, 0, sizeof(ver));
   ver.Version = D3D_ROOT_SIGNATURE_VERSION_1_0;
   ver.Desc_1_0.NumParameters = 1;
   ver.Desc_1_0.pParameters = &param;
   return d12p_pso_open_rs(dev, &ver, rs, &stage);
}

/* 两个描述符表的根签名：0 号是 t0 的一个 SRV，1 号是 u0 的一个 UAV，可见性 ALL。
 * 计算着色器按采样读多重采样纹理时用。 */
static HRESULT
d12p_fl_rs_cs(ID3D12Device *dev, ID3D12RootSignature **rs)
{
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   D3D12_ROOT_PARAMETER param[2];
   D3D12_DESCRIPTOR_RANGE range[2];
   const char *stage = "rs";

   memset(range, 0, sizeof(range));
   range[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
   range[0].NumDescriptors = 1;
   range[0].BaseShaderRegister = 0;
   range[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
   range[1].NumDescriptors = 1;
   range[1].BaseShaderRegister = 0;
   memset(param, 0, sizeof(param));
   for (unsigned i = 0; i < 2; i++) {
      param[i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
      param[i].DescriptorTable.NumDescriptorRanges = 1;
      param[i].DescriptorTable.pDescriptorRanges = &range[i];
      param[i].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
   }
   memset(&ver, 0, sizeof(ver));
   ver.Version = D3D_ROOT_SIGNATURE_VERSION_1_0;
   ver.Desc_1_0.NumParameters = 2;
   ver.Desc_1_0.pParameters = param;
   return d12p_pso_open_rs(dev, &ver, rs, &stage);
}

/* 一份绘制用的管线状态参数 */
typedef struct D12P_FL_PSO_DESC {
   const char *vs; /* 着色器名，取本组自己的表 */
   const char *ps;
   unsigned nrt; /* 渲染目标个数：0 = 不绑渲染目标 */
   DXGI_FORMAT rtv; /* 第一个渲染目标的格式；nrt 为 0 时不用 */
   unsigned samples; /* SampleDesc.Count，0 按 1 */
   unsigned forced; /* 光栅化状态的 ForcedSampleCount */
   unsigned sample_mask;
   int logic_op; /* 0 = 关；否则是 D3D12_LOGIC_OP_* 的取值 */
} D12P_FL_PSO_DESC;

/* 按参数建一份图形管线状态。剔除关（两块三角形的绕向不同）、深度与模板关、没有输入
 * 布局（顶点着色器只按 SV_VertexID 出顶点）。 */
static HRESULT
d12p_fl_pso_create(ID3D12Device *dev, ID3D12RootSignature *rs, const D12P_FL_PSO_DESC *p,
                   ID3D12PipelineState **pso)
{
   const struct d12p_pso_dxil *vs = d12p_fl_find(p->vs);
   const struct d12p_pso_dxil *ps = d12p_fl_find(p->ps);
   D3D12_GRAPHICS_PIPELINE_STATE_DESC desc;
   D3D12_BLEND_DESC blend;
   D3D12_RASTERIZER_DESC rast;
   D3D12_DEPTH_STENCIL_DESC ds;

   *pso = NULL;
   if (!d12p_pso_container_ok(vs) || !d12p_pso_container_ok(ps))
      return E_FAIL;
   memset(&desc, 0, sizeof(desc));
   desc.pRootSignature = rs;
   desc.VS.pShaderBytecode = vs->bytes;
   desc.VS.BytecodeLength = vs->size;
   desc.PS.pShaderBytecode = ps->bytes;
   desc.PS.BytecodeLength = ps->size;
   d12p_gfx_default_blend(&blend);
   if (p->logic_op != 0) {
      blend.RenderTarget[0].LogicOpEnable = TRUE;
      blend.RenderTarget[0].LogicOp = (D3D12_LOGIC_OP)p->logic_op;
   }
   d12p_gfx_default_rasterizer(&rast);
   rast.CullMode = D3D12_CULL_MODE_NONE;
   rast.ForcedSampleCount = p->forced;
   d12p_gfx_default_depth_stencil(&ds);
   ds.DepthEnable = FALSE;
   ds.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
   ds.StencilEnable = FALSE;
   desc.BlendState = blend;
   desc.RasterizerState = rast;
   desc.DepthStencilState = ds;
   desc.SampleMask = p->sample_mask;
   desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
   desc.NumRenderTargets = p->nrt;
   if (p->nrt != 0)
      desc.RTVFormats[0] = p->rtv;
   desc.DSVFormat = DXGI_FORMAT_UNKNOWN;
   desc.SampleDesc.Count = p->samples != 0u ? p->samples : 1u;
   desc.SampleDesc.Quality = 0;
   return dev->lpVtbl->CreateGraphicsPipelineState(dev, &desc, &IID_ID3D12PipelineState, (void **)pso);
}

/* 逻辑运算：清成 0x5A 之后盖满视口写 0xFF，按 op 做逻辑运算。UINT 格式的清除值按
 * 数值换算（浮点 90.0 换成 0x5A），不按 0～1 的比例换算；换算失败时值的核对会失败。 */
static int
d12p_fl_scene_logicop(const D12P_FL_SIDE *side, ID3D12Device *dev, D3D12_LOGIC_OP op, unsigned *words)
{
   D12P_FL_PSO_DESC pd;
   D12P_FL_REC rec;
   D12P_DRAW_PASS pass;
   D12P_FL_TEX t;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   ID3D12DescriptorHeap *rtv_heap = NULL;
   D3D12_CPU_DESCRIPTOR_HANDLE rtv;
   UINT inc;
   const float clear[4] = { 90.0f, 90.0f, 90.0f, 90.0f };
   const char *stage = "rs";
   HRESULT hr = E_FAIL;
   int ok = 0;

   memset(&rec, 0, sizeof(rec));
   memset(&pass, 0, sizeof(pass));
   memset(&t, 0, sizeof(t));
   memset(&rtv, 0, sizeof(rtv));
   rec.stage = "ok";
   rec.close_hr = E_FAIL;
   rec.read_hr = E_FAIL;
   rec.removed = E_FAIL;
   rec.wait = WAIT_FAILED;

   hr = d12p_fl_rs_empty(dev, &rs);
   if (FAILED(hr) || rs == NULL)
      goto setup_fail;
   stage = "pass";
   hr = d12p_draw_pass_create(dev, &pass);
   if (FAILED(hr) || pass.list == NULL)
      goto setup_fail;
   stage = "tex";
   hr = d12p_fl_tex_open(dev, DXGI_FORMAT_R8G8B8A8_UINT, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, 1, &t);
   if (FAILED(hr))
      goto setup_fail;
   stage = "rtv_heap";
   hr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE,
                           &rtv_heap);
   if (FAILED(hr) || rtv_heap == NULL)
      goto setup_fail;
   inc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
   rtv = d12p_tex_desc_slot(rtv_heap, 0, inc);
   dev->lpVtbl->CreateRenderTargetView(dev, t.tex, NULL, rtv);
   stage = "pso";
   memset(&pd, 0, sizeof(pd));
   pd.vs = "fl_full_vs";
   pd.ps = "fl_uint_ps";
   pd.nrt = 1;
   pd.rtv = DXGI_FORMAT_R8G8B8A8_UINT;
   pd.samples = 1;
   pd.sample_mask = UINT_MAX;
   pd.logic_op = (int)op;
   hr = d12p_fl_pso_create(dev, rs, &pd, &pso);
   if (FAILED(hr) || pso == NULL)
      goto setup_fail;

   d12p_compute_transition(pass.list, t.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
   pass.list->lpVtbl->ClearRenderTargetView(pass.list, rtv, clear, 0, NULL);
   pass.list->lpVtbl->OMSetRenderTargets(pass.list, 1, &rtv, FALSE, NULL);
   d12p_fl_viewport(pass.list);
   /* 命令列表开头的根签名未定义，设管线状态不会设根签名，绘制前要单独设图形根签名 */
   pass.list->lpVtbl->SetGraphicsRootSignature(pass.list, rs);
   pass.list->lpVtbl->SetPipelineState(pass.list, pso);
   pass.list->lpVtbl->IASetPrimitiveTopology(pass.list, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   pass.list->lpVtbl->DrawInstanced(pass.list, 3, 1, 0, 0);
   d12p_fl_tex_copy(pass.list, &t, D3D12_RESOURCE_STATE_RENDER_TARGET);
   d12p_fl_finish(dev, &pass, &t, words, &rec);
   ok = rec.stage[0] == 'o';
   goto done;

setup_fail:
   rec.stage = stage;
   rec.setup_hr = FAILED(hr) ? hr : E_FAIL;
done:
   d12p_fl_rec_line(side, &rec, 0, 1, 1, UINT_MAX);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (rtv_heap != NULL)
      rtv_heap->lpVtbl->Release(rtv_heap);
   d12p_fl_tex_close(&t);
   d12p_draw_pass_destroy(&pass);
   return ok;
}

/* 与目标无关的光栅化：16x16 的单采样 R32_UINT 渲染目标，强制采样数 forced，两块斜边
 * 三角形，像素着色器写覆盖位数。 */
static int
d12p_fl_scene_cov_rt(const D12P_FL_SIDE *side, ID3D12Device *dev, unsigned forced, unsigned *words)
{
   D12P_FL_PSO_DESC pd;
   D12P_FL_REC rec;
   D12P_DRAW_PASS pass;
   D12P_FL_TEX t;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   ID3D12DescriptorHeap *rtv_heap = NULL;
   D3D12_CPU_DESCRIPTOR_HANDLE rtv;
   UINT inc;
   const float clear[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
   const char *stage = "rs";
   HRESULT hr = E_FAIL;
   int ok = 0;

   memset(&rec, 0, sizeof(rec));
   memset(&pass, 0, sizeof(pass));
   memset(&t, 0, sizeof(t));
   memset(&rtv, 0, sizeof(rtv));
   rec.stage = "ok";
   rec.close_hr = E_FAIL;
   rec.read_hr = E_FAIL;
   rec.removed = E_FAIL;
   rec.wait = WAIT_FAILED;

   hr = d12p_fl_rs_empty(dev, &rs);
   if (FAILED(hr) || rs == NULL)
      goto setup_fail;
   stage = "pass";
   hr = d12p_draw_pass_create(dev, &pass);
   if (FAILED(hr) || pass.list == NULL)
      goto setup_fail;
   stage = "tex";
   hr = d12p_fl_tex_open(dev, DXGI_FORMAT_R32_UINT, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, 1, &t);
   if (FAILED(hr))
      goto setup_fail;
   stage = "rtv_heap";
   hr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE,
                           &rtv_heap);
   if (FAILED(hr) || rtv_heap == NULL)
      goto setup_fail;
   inc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
   rtv = d12p_tex_desc_slot(rtv_heap, 0, inc);
   dev->lpVtbl->CreateRenderTargetView(dev, t.tex, NULL, rtv);
   stage = "pso";
   memset(&pd, 0, sizeof(pd));
   pd.vs = "fl_tri_vs";
   pd.ps = "fl_cov_ps";
   pd.nrt = 1;
   pd.rtv = DXGI_FORMAT_R32_UINT;
   pd.samples = 1;
   pd.forced = forced;
   pd.sample_mask = UINT_MAX;
   hr = d12p_fl_pso_create(dev, rs, &pd, &pso);
   if (FAILED(hr) || pso == NULL)
      goto setup_fail;

   d12p_compute_transition(pass.list, t.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
   pass.list->lpVtbl->ClearRenderTargetView(pass.list, rtv, clear, 0, NULL);
   pass.list->lpVtbl->OMSetRenderTargets(pass.list, 1, &rtv, FALSE, NULL);
   d12p_fl_viewport(pass.list);
   pass.list->lpVtbl->SetGraphicsRootSignature(pass.list, rs);
   pass.list->lpVtbl->SetPipelineState(pass.list, pso);
   pass.list->lpVtbl->IASetPrimitiveTopology(pass.list, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   pass.list->lpVtbl->DrawInstanced(pass.list, 6, 1, 0, 0);
   d12p_fl_tex_copy(pass.list, &t, D3D12_RESOURCE_STATE_RENDER_TARGET);
   d12p_fl_finish(dev, &pass, &t, words, &rec);
   ok = rec.stage[0] == 'o';
   goto done;

setup_fail:
   rec.stage = stage;
   rec.setup_hr = FAILED(hr) ? hr : E_FAIL;
done:
   d12p_fl_rec_line(side, &rec, forced, 1, 1, UINT_MAX);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (rtv_heap != NULL)
      rtv_heap->lpVtbl->Release(rtv_heap);
   d12p_fl_tex_close(&t);
   d12p_draw_pass_destroy(&pass);
   return ok;
}

/* 只绑可读写资源：不绑渲染目标与深度模板，像素着色器把覆盖位数写到 16x16 的
 * R32_UINT 纹理；管线状态的 SampleDesc.Count 取 samples，强制采样数取 forced。
 * 两种用法：只绑可读写资源时的强制采样数（samples=1、forced=N），无输出渲染的采样数
 * （forced=0、samples=N）。vs 与 ps 是本组表里的着色器名：覆盖位数一类用 fl_tri_vs 与
 * fl_uav_ps，读光栅化采样数一类用 fl_full_vs 与 fl_sampleinfo_ps（每个纹素都被写）。 */
static int
d12p_fl_scene_cov_uav(const D12P_FL_SIDE *side, ID3D12Device *dev, const char *vs, const char *ps,
                      unsigned forced, unsigned samples, unsigned *words)
{
   D12P_FL_PSO_DESC pd;
   D12P_FL_REC rec;
   D12P_DRAW_PASS pass;
   D12P_FL_TEX t;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   ID3D12DescriptorHeap *vis_heap = NULL, *cpu_heap = NULL;
   D3D12_UNORDERED_ACCESS_VIEW_DESC uav;
   D3D12_GPU_DESCRIPTOR_HANDLE gpu;
   D3D12_CPU_DESCRIPTOR_HANDLE cpu_slot;
   D3D12_RESOURCE_BARRIER barrier;
   UINT inc = 0;
   const UINT clear_zero[4] = { 0, 0, 0, 0 };
   const char *stage = "rs";
   HRESULT hr = E_FAIL;
   int ok = 0;

   memset(&rec, 0, sizeof(rec));
   memset(&pass, 0, sizeof(pass));
   memset(&t, 0, sizeof(t));
   memset(&uav, 0, sizeof(uav));
   memset(&gpu, 0, sizeof(gpu));
   memset(&cpu_slot, 0, sizeof(cpu_slot));
   rec.stage = "ok";
   rec.close_hr = E_FAIL;
   rec.read_hr = E_FAIL;
   rec.removed = E_FAIL;
   rec.wait = WAIT_FAILED;

   hr = d12p_fl_rs_uav(dev, &rs);
   if (FAILED(hr) || rs == NULL)
      goto setup_fail;
   stage = "pass";
   hr = d12p_draw_pass_create(dev, &pass);
   if (FAILED(hr) || pass.list == NULL)
      goto setup_fail;
   stage = "tex";
   hr = d12p_fl_tex_open(dev, DXGI_FORMAT_R32_UINT, 1, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, 1, &t);
   if (FAILED(hr))
      goto setup_fail;
   stage = "vis_heap";
   hr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1,
                           D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, &vis_heap);
   if (FAILED(hr) || vis_heap == NULL)
      goto setup_fail;
   stage = "cpu_heap";
   hr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE,
                           &cpu_heap);
   if (FAILED(hr) || cpu_heap == NULL)
      goto setup_fail;
   stage = "increment";
   inc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
   if (inc == 0)
      goto setup_fail;
   uav.Format = DXGI_FORMAT_R32_UINT;
   uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
   cpu_slot = d12p_tex_desc_slot(cpu_heap, 0, inc);
   dev->lpVtbl->CreateUnorderedAccessView(dev, t.tex, NULL, &uav, cpu_slot);
   dev->lpVtbl->CreateUnorderedAccessView(dev, t.tex, NULL, &uav, d12p_tex_desc_slot(vis_heap, 0, inc));
   vis_heap->lpVtbl->GetGPUDescriptorHandleForHeapStart(vis_heap, &gpu);
   stage = "pso";
   memset(&pd, 0, sizeof(pd));
   pd.vs = vs;
   pd.ps = ps;
   pd.rtv = DXGI_FORMAT_UNKNOWN;
   pd.samples = samples;
   pd.forced = forced;
   pd.sample_mask = UINT_MAX;
   hr = d12p_fl_pso_create(dev, rs, &pd, &pso);
   if (FAILED(hr) || pso == NULL)
      goto setup_fail;

   d12p_compute_transition(pass.list, t.tex, D3D12_RESOURCE_STATE_COMMON,
                           D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
   pass.list->lpVtbl->SetDescriptorHeaps(pass.list, 1, &vis_heap);
   pass.list->lpVtbl->ClearUnorderedAccessViewUint(pass.list, gpu, cpu_slot, t.tex, clear_zero, 0, NULL);
   pass.list->lpVtbl->SetGraphicsRootSignature(pass.list, rs);
   pass.list->lpVtbl->SetGraphicsRootDescriptorTable(pass.list, 0, gpu);
   d12p_fl_viewport(pass.list);
   pass.list->lpVtbl->SetPipelineState(pass.list, pso);
   pass.list->lpVtbl->IASetPrimitiveTopology(pass.list, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   pass.list->lpVtbl->DrawInstanced(pass.list, 6, 1, 0, 0);
   /* 写到可读写资源之后的屏障：拷贝前要让写对其他单元可见 */
   memset(&barrier, 0, sizeof(barrier));
   barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
   barrier.UAV.pResource = t.tex;
   pass.list->lpVtbl->ResourceBarrier(pass.list, 1, &barrier);
   d12p_fl_tex_copy(pass.list, &t, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
   d12p_fl_finish(dev, &pass, &t, words, &rec);
   ok = rec.stage[0] == 'o';
   goto done;

setup_fail:
   rec.stage = stage;
   rec.setup_hr = FAILED(hr) ? hr : E_FAIL;
done:
   d12p_fl_rec_line(side, &rec, forced, samples, 0, UINT_MAX);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (cpu_heap != NULL)
      cpu_heap->lpVtbl->Release(cpu_heap);
   if (vis_heap != NULL)
      vis_heap->lpVtbl->Release(vis_heap);
   d12p_fl_tex_close(&t);
   d12p_draw_pass_destroy(&pass);
   return ok;
}

/* 强制采样数 1 配多重采样目标：16x16 的 4 倍采样 R8G8B8A8_UNORM 目标，清除为黑，
 * SampleMask 由调用方给出，两块三角形写白；随后计算着色器按采样读出 4 个采样，每个
 * 采样一个位写到单采样的 R32_UINT 纹理，再拷进回读缓冲。 */
static int
d12p_fl_scene_fsc1(const D12P_FL_SIDE *side, ID3D12Device *dev, unsigned sample_mask, unsigned *words)
{
   D12P_FL_PSO_DESC pd;
   D12P_FL_REC rec;
   D12P_DRAW_PASS pass;
   D12P_FL_TEX msaa, out;
   ID3D12RootSignature *rs_draw = NULL, *rs_cs = NULL;
   ID3D12PipelineState *pso = NULL, *cs_pso = NULL;
   ID3D12DescriptorHeap *rtv_heap = NULL, *vis_heap = NULL;
   D3D12_CPU_DESCRIPTOR_HANDLE rtv;
   D3D12_SHADER_RESOURCE_VIEW_DESC srv;
   D3D12_UNORDERED_ACCESS_VIEW_DESC uav;
   D3D12_GPU_DESCRIPTOR_HANDLE gpu_srv, gpu_uav;
   D3D12_RESOURCE_BARRIER barrier;
   const struct d12p_pso_dxil *cs = d12p_fl_find("fl_msaa_read_cs");
   UINT inc = 0;
   const float clear[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
   const char *stage = "container";
   HRESULT hr = E_FAIL;
   int ok = 0;

   memset(&rec, 0, sizeof(rec));
   memset(&pass, 0, sizeof(pass));
   memset(&msaa, 0, sizeof(msaa));
   memset(&out, 0, sizeof(out));
   memset(&rtv, 0, sizeof(rtv));
   memset(&srv, 0, sizeof(srv));
   memset(&uav, 0, sizeof(uav));
   memset(&gpu_srv, 0, sizeof(gpu_srv));
   memset(&gpu_uav, 0, sizeof(gpu_uav));
   rec.stage = "ok";
   rec.close_hr = E_FAIL;
   rec.read_hr = E_FAIL;
   rec.removed = E_FAIL;
   rec.wait = WAIT_FAILED;

   if (!d12p_pso_container_ok(cs))
      goto setup_fail;
   stage = "rs_draw";
   hr = d12p_fl_rs_empty(dev, &rs_draw);
   if (FAILED(hr) || rs_draw == NULL)
      goto setup_fail;
   stage = "rs_cs";
   hr = d12p_fl_rs_cs(dev, &rs_cs);
   if (FAILED(hr) || rs_cs == NULL)
      goto setup_fail;
   stage = "pass";
   hr = d12p_draw_pass_create(dev, &pass);
   if (FAILED(hr) || pass.list == NULL)
      goto setup_fail;
   stage = "msaa_tex";
   hr = d12p_fl_tex_open(dev, DXGI_FORMAT_R8G8B8A8_UNORM, D12P_FL_MSAA, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                         0, &msaa);
   if (FAILED(hr))
      goto setup_fail;
   stage = "out_tex";
   hr = d12p_fl_tex_open(dev, DXGI_FORMAT_R32_UINT, 1, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, 1, &out);
   if (FAILED(hr))
      goto setup_fail;
   stage = "rtv_heap";
   hr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE,
                           &rtv_heap);
   if (FAILED(hr) || rtv_heap == NULL)
      goto setup_fail;
   stage = "vis_heap";
   hr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 2,
                           D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, &vis_heap);
   if (FAILED(hr) || vis_heap == NULL)
      goto setup_fail;
   inc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
   rtv = d12p_tex_desc_slot(rtv_heap, 0, inc);
   dev->lpVtbl->CreateRenderTargetView(dev, msaa.tex, NULL, rtv);
   stage = "descriptors";
   inc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
   if (inc == 0)
      goto setup_fail;
   srv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
   srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DMS;
   srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
   dev->lpVtbl->CreateShaderResourceView(dev, msaa.tex, &srv, d12p_tex_desc_slot(vis_heap, 0, inc));
   uav.Format = DXGI_FORMAT_R32_UINT;
   uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
   dev->lpVtbl->CreateUnorderedAccessView(dev, out.tex, NULL, &uav, d12p_tex_desc_slot(vis_heap, 1, inc));
   vis_heap->lpVtbl->GetGPUDescriptorHandleForHeapStart(vis_heap, &gpu_srv);
   gpu_uav.ptr = gpu_srv.ptr + (UINT64)inc;
   stage = "pso";
   memset(&pd, 0, sizeof(pd));
   pd.vs = "fl_tri_vs";
   pd.ps = "fl_solid_ps";
   pd.nrt = 1;
   pd.rtv = DXGI_FORMAT_R8G8B8A8_UNORM;
   pd.samples = D12P_FL_MSAA;
   pd.forced = 1;
   pd.sample_mask = sample_mask;
   hr = d12p_fl_pso_create(dev, rs_draw, &pd, &pso);
   if (FAILED(hr) || pso == NULL)
      goto setup_fail;
   stage = "cs_pso";
   hr = d12p_pso_open_cs(dev, rs_cs, cs, &cs_pso);
   if (FAILED(hr) || cs_pso == NULL)
      goto setup_fail;

   d12p_compute_transition(pass.list, msaa.tex, D3D12_RESOURCE_STATE_COMMON,
                           D3D12_RESOURCE_STATE_RENDER_TARGET);
   pass.list->lpVtbl->ClearRenderTargetView(pass.list, rtv, clear, 0, NULL);
   pass.list->lpVtbl->OMSetRenderTargets(pass.list, 1, &rtv, FALSE, NULL);
   d12p_fl_viewport(pass.list);
   /* 绘制用空的图形根签名；其后的计算着色器另设计算根签名 */
   pass.list->lpVtbl->SetGraphicsRootSignature(pass.list, rs_draw);
   pass.list->lpVtbl->SetPipelineState(pass.list, pso);
   pass.list->lpVtbl->IASetPrimitiveTopology(pass.list, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   pass.list->lpVtbl->DrawInstanced(pass.list, 6, 1, 0, 0);
   d12p_compute_transition(pass.list, msaa.tex, D3D12_RESOURCE_STATE_RENDER_TARGET,
                           D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
   d12p_compute_transition(pass.list, out.tex, D3D12_RESOURCE_STATE_COMMON,
                           D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
   pass.list->lpVtbl->SetDescriptorHeaps(pass.list, 1, &vis_heap);
   pass.list->lpVtbl->SetComputeRootSignature(pass.list, rs_cs);
   pass.list->lpVtbl->SetComputeRootDescriptorTable(pass.list, 0, gpu_srv);
   pass.list->lpVtbl->SetComputeRootDescriptorTable(pass.list, 1, gpu_uav);
   pass.list->lpVtbl->SetPipelineState(pass.list, cs_pso);
   pass.list->lpVtbl->Dispatch(pass.list, D12P_FL_SIZE / 8u, D12P_FL_SIZE / 8u, 1);
   memset(&barrier, 0, sizeof(barrier));
   barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
   barrier.UAV.pResource = out.tex;
   pass.list->lpVtbl->ResourceBarrier(pass.list, 1, &barrier);
   d12p_fl_tex_copy(pass.list, &out, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
   d12p_fl_finish(dev, &pass, &out, words, &rec);
   ok = rec.stage[0] == 'o';
   goto done;

setup_fail:
   rec.stage = stage;
   rec.setup_hr = FAILED(hr) ? hr : E_FAIL;
done:
   d12p_fl_rec_line(side, &rec, 1, D12P_FL_MSAA, 1, sample_mask);
   if (cs_pso != NULL)
      cs_pso->lpVtbl->Release(cs_pso);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs_cs != NULL)
      rs_cs->lpVtbl->Release(rs_cs);
   if (rs_draw != NULL)
      rs_draw->lpVtbl->Release(rs_draw);
   if (vis_heap != NULL)
      vis_heap->lpVtbl->Release(vis_heap);
   if (rtv_heap != NULL)
      rtv_heap->lpVtbl->Release(rtv_heap);
   d12p_fl_tex_close(&out);
   d12p_fl_tex_close(&msaa);
   d12p_draw_pass_destroy(&pass);
   return ok;
}

/* WARP 参照设备：整个 -fl 运行只建一台，第一次用到时建。按 11_1 建（WARP 支持 12_x）：
 * 强制采样数 16 与强制采样数 1 配多重采样目标在 11_1 的设备上才被运行时放行。 */
static ID3D12Device *d12p_fl_ref;
static int d12p_fl_ref_tried;
static unsigned d12p_fl_ref_level;
static char d12p_fl_ref_why[192];

static ID3D12Device *
d12p_fl_ref_device(PfnD3D12CreateDevice create12)
{
   D12P_DLLNOTES notes;
   IDXGIFactory1 *fac = NULL;
   IDXGIFactory4 *fac4 = NULL;
   IDXGIAdapter1 *ad = NULL;
   HRESULT hr;

   if (d12p_fl_ref_tried)
      return d12p_fl_ref;
   d12p_fl_ref_tried = 1;
   if (FAILED(CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&fac)) || fac == NULL) {
      snprintf(d12p_fl_ref_why, sizeof(d12p_fl_ref_why), "warp adapter: CreateDXGIFactory1 failed");
      goto done;
   }
   if (FAILED(fac->lpVtbl->QueryInterface(fac, &IID_IDXGIFactory4, (void **)&fac4)) || fac4 == NULL) {
      snprintf(d12p_fl_ref_why, sizeof(d12p_fl_ref_why), "warp adapter: IDXGIFactory4 unavailable");
      goto done;
   }
   if (FAILED(fac4->lpVtbl->EnumWarpAdapter(fac4, &IID_IDXGIAdapter1, (void **)&ad)) || ad == NULL) {
      snprintf(d12p_fl_ref_why, sizeof(d12p_fl_ref_why), "warp adapter: EnumWarpAdapter failed");
      goto done;
   }
   hr = d12p_create12(create12, (IUnknown *)ad, (unsigned)D3D_FEATURE_LEVEL_11_1, &notes, &d12p_fl_ref, NULL);
   if (d12p_fl_ref == NULL)
      snprintf(d12p_fl_ref_why, sizeof(d12p_fl_ref_why), "warp device requested=0x%x hr=0x%08lx",
               (unsigned)D3D_FEATURE_LEVEL_11_1, (unsigned long)hr);
   else
      d12p_fl_ref_level = (unsigned)D3D_FEATURE_LEVEL_11_1;
   printf("D12P-FL stage=warp_reference requested=0x%x hr=0x%08lx level=0x%x\n",
          (unsigned)D3D_FEATURE_LEVEL_11_1, (unsigned long)hr, d12p_fl_ref_level);
done:
   if (ad != NULL)
      ad->lpVtbl->Release(ad);
   if (fac4 != NULL)
      fac4->lpVtbl->Release(fac4);
   if (fac != NULL)
      fac->lpVtbl->Release(fac);
   return d12p_fl_ref;
}

static void
d12p_fl_ref_close(void)
{
   if (d12p_fl_ref != NULL)
      d12p_fl_ref->lpVtbl->Release(d12p_fl_ref);
   d12p_fl_ref = NULL;
}

/* 16x16 个值里的最大值 */
static unsigned
d12p_fl_max(const unsigned *w)
{
   unsigned m = 0;

   for (unsigned i = 0; i < D12P_FL_PIXELS; i++)
      if (w[i] > m)
         m = w[i];
   return m;
}

/* 逐像素比对本驱动与 WARP 的读回值。per_sample 为 1 时两侧的值是逐采样的位掩码，
 * 第一个不同的位当作采样号打印。返回不一致的像素数，并把第一个不同写进 why。 */
static unsigned
d12p_fl_report_same(const D12P_FL_SIDE *side, const unsigned *got, const unsigned *warp, int per_sample,
                    char *why, size_t whysz)
{
   unsigned mismatch = 0, first = 0;
   unsigned diff, bit;

   for (unsigned i = 0; i < D12P_FL_PIXELS; i++) {
      if (got[i] != warp[i]) {
         if (mismatch == 0)
            first = i;
         mismatch++;
      }
   }
   printf("D12P-FL a%u test=%s compare judged=%u mismatch=%u driver_max=%u warp_max=%u\n", side->idx,
          side->test, D12P_FL_PIXELS, mismatch, d12p_fl_max(got), d12p_fl_max(warp));
   if (mismatch == 0)
      return 0;
   diff = got[first] ^ warp[first];
   for (bit = 0; ((diff >> bit) & 1u) == 0u; bit++) {
   }
   if (per_sample) {
      printf("D12P-FL a%u test=%s first_diff x=%u y=%u sample=%u driver=0x%08x warp=0x%08x\n", side->idx,
             side->test, first % D12P_FL_SIZE, first / D12P_FL_SIZE, bit, got[first], warp[first]);
      snprintf(why, whysz, "mismatch=%u/%u first x=%u y=%u sample=%u driver=0x%08x warp=0x%08x", mismatch,
               D12P_FL_PIXELS, first % D12P_FL_SIZE, first / D12P_FL_SIZE, bit, got[first], warp[first]);
   } else {
      printf("D12P-FL a%u test=%s first_diff x=%u y=%u driver=0x%08x warp=0x%08x\n", side->idx, side->test,
             first % D12P_FL_SIZE, first / D12P_FL_SIZE, got[first], warp[first]);
      snprintf(why, whysz, "mismatch=%u/%u first x=%u y=%u driver=0x%08x warp=0x%08x", mismatch,
               D12P_FL_PIXELS, first % D12P_FL_SIZE, first / D12P_FL_SIZE, got[first], warp[first]);
   }
   return mismatch;
}

/* 全覆盖像素的期望值：两侧的最大值都等于 want 才算对 */
static void
d12p_fl_report_max(const D12P_FL_SIDE *side, unsigned want, const unsigned *got, const unsigned *warp,
                   char *why, size_t whysz)
{
   const unsigned dm = d12p_fl_max(got), wm = d12p_fl_max(warp);

   if (dm == want && wm == want)
      return;
   printf("D12P-FL a%u test=%s max_check driver_max=%u warp_max=%u want=%u\n", side->idx, side->test, dm, wm,
          want);
   snprintf(why, whysz, "max driver=%u warp=%u want=%u", dm, wm, want);
}

/* 每个像素都等于 want 才算对 */
static void
d12p_fl_report_exact(const D12P_FL_SIDE *side, unsigned want, const unsigned *got, char *why, size_t whysz)
{
   for (unsigned i = 0; i < D12P_FL_PIXELS; i++) {
      if (got[i] == want)
         continue;
      printf("D12P-FL a%u test=%s value_check x=%u y=%u driver=0x%08x want=0x%08x\n", side->idx, side->test,
             i % D12P_FL_SIZE, i / D12P_FL_SIZE, got[i], want);
      snprintf(why, whysz, "x=%u y=%u driver=0x%08x want=0x%08x", i % D12P_FL_SIZE, i / D12P_FL_SIZE, got[i],
               want);
      return;
   }
}

/* fl_logicop：XOR、AND、OR 各一遍。每一项两侧各跑一次，比读回值，再核对每个分量等于
 * D3D 逻辑运算的定义值（0x5A 与 0xFF 逐位运算的结果）。 */
static void
d12p_fl_item_logicop(unsigned idx, ID3D12Device *dev, ID3D12Device *ref)
{
   static const struct {
      const char *name;
      D3D12_LOGIC_OP op;
      unsigned want;
   } ops[3] = {
      { "xor", D3D12_LOGIC_OP_XOR, 0xa5a5a5a5u },
      { "and", D3D12_LOGIC_OP_AND, 0x5a5a5a5au },
      { "or", D3D12_LOGIC_OP_OR, 0xffffffffu },
   };
   D12P_FL_SIDE side;
   unsigned got[D12P_FL_PIXELS], warp[D12P_FL_PIXELS];
   char why[256] = "";
   int ok = 1;

   memset(&side, 0, sizeof(side));
   side.idx = idx;
   side.test = "fl_logicop";
   for (unsigned i = 0; i < 3; i++) {
      side.name = "driver";
      if (!d12p_fl_scene_logicop(&side, dev, ops[i].op, got)) {
         snprintf(why, sizeof(why), "logic_op=%s driver scene failed", ops[i].name);
         ok = 0;
         break;
      }
      side.name = "warp";
      if (!d12p_fl_scene_logicop(&side, ref, ops[i].op, warp)) {
         snprintf(why, sizeof(why), "logic_op=%s warp scene failed", ops[i].name);
         ok = 0;
         break;
      }
      if (d12p_fl_report_same(&side, got, warp, 0, why, sizeof(why)) != 0) {
         ok = 0;
         break;
      }
      d12p_fl_report_exact(&side, ops[i].want, got, why, sizeof(why));
      if (why[0] != '\0') {
         ok = 0;
         break;
      }
   }
   d12p_test("fl_logicop", ok, why);
}

/* tir_cov_<N>：单采样渲染目标配强制采样数 N。比读回值，再核对两侧的最大值都是 N
 * （最内侧的像素被全部采样覆盖）。 */
static void
d12p_fl_item_cov_rt(unsigned idx, ID3D12Device *dev, ID3D12Device *ref, unsigned forced)
{
   D12P_FL_SIDE side;
   unsigned got[D12P_FL_PIXELS], warp[D12P_FL_PIXELS];
   char test[64];
   char why[256] = "";
   int ok = 1;

   snprintf(test, sizeof(test), "tir_cov_%u", forced);
   memset(&side, 0, sizeof(side));
   side.idx = idx;
   side.test = test;
   side.name = "driver";
   if (!d12p_fl_scene_cov_rt(&side, dev, forced, got)) {
      snprintf(why, sizeof(why), "forced=%u driver scene failed", forced);
      ok = 0;
   }
   if (ok) {
      side.name = "warp";
      if (!d12p_fl_scene_cov_rt(&side, ref, forced, warp)) {
         snprintf(why, sizeof(why), "forced=%u warp scene failed", forced);
         ok = 0;
      }
   }
   if (ok) {
      if (d12p_fl_report_same(&side, got, warp, 0, why, sizeof(why)) == 0)
         d12p_fl_report_max(&side, forced, got, warp, why, sizeof(why));
      ok = why[0] == '\0';
   }
   d12p_test(test, ok, why);
}

/* 只绑可读写资源的一项：uavonly_fsc_<N>（forced=N、samples=1）或
 * noout_samples_<N>（forced=0、samples=N）。比读回值，再核对两侧的最大值都是 want_max。 */
static void
d12p_fl_item_cov_uav(unsigned idx, ID3D12Device *dev, ID3D12Device *ref, const char *test, unsigned forced,
                     unsigned samples, unsigned want_max)
{
   D12P_FL_SIDE side;
   unsigned got[D12P_FL_PIXELS], warp[D12P_FL_PIXELS];
   char why[256] = "";
   int ok = 1;

   memset(&side, 0, sizeof(side));
   side.idx = idx;
   side.test = test;
   side.name = "driver";
   if (!d12p_fl_scene_cov_uav(&side, dev, "fl_tri_vs", "fl_uav_ps", forced, samples, got)) {
      snprintf(why, sizeof(why), "forced=%u samples=%u driver scene failed", forced, samples);
      ok = 0;
   }
   if (ok) {
      side.name = "warp";
      if (!d12p_fl_scene_cov_uav(&side, ref, "fl_tri_vs", "fl_uav_ps", forced, samples, warp)) {
         snprintf(why, sizeof(why), "forced=%u samples=%u warp scene failed", forced, samples);
         ok = 0;
      }
   }
   if (ok) {
      if (d12p_fl_report_same(&side, got, warp, 0, why, sizeof(why)) == 0)
         d12p_fl_report_max(&side, want_max, got, warp, why, sizeof(why));
      ok = why[0] == '\0';
   }
   d12p_test(test, ok, why);
}

/* fsc1_msaa：4 倍采样目标配强制采样数 1，SampleMask 取 0x1 与 0xF 各一遍。比逐采样的
 * 位掩码，再核对两侧的最大掩码就是 SampleMask 里置的位：0x1 时只有 0 号采样被写。 */
static void
d12p_fl_item_fsc1(unsigned idx, ID3D12Device *dev, ID3D12Device *ref)
{
   static const unsigned masks[2] = { 0x1u, 0xfu };
   D12P_FL_SIDE side;
   unsigned got[D12P_FL_PIXELS], warp[D12P_FL_PIXELS];
   char why[256] = "";
   int ok = 1;

   memset(&side, 0, sizeof(side));
   side.idx = idx;
   side.test = "fsc1_msaa";
   for (unsigned i = 0; i < 2; i++) {
      side.name = "driver";
      if (!d12p_fl_scene_fsc1(&side, dev, masks[i], got)) {
         snprintf(why, sizeof(why), "SampleMask=0x%x driver scene failed", masks[i]);
         ok = 0;
         break;
      }
      side.name = "warp";
      if (!d12p_fl_scene_fsc1(&side, ref, masks[i], warp)) {
         snprintf(why, sizeof(why), "SampleMask=0x%x warp scene failed", masks[i]);
         ok = 0;
         break;
      }
      if (d12p_fl_report_same(&side, got, warp, 1, why, sizeof(why)) != 0) {
         ok = 0;
         break;
      }
      d12p_fl_report_max(&side, masks[i], got, warp, why, sizeof(why));
      if (why[0] != '\0') {
         ok = 0;
         break;
      }
   }
   d12p_test("fsc1_msaa", ok, why);
}

/* fsc_sampleinfo_<c>：无附件、ForcedSampleCount=c、SampleDesc.Count=1，像素着色器把
 * GetRenderTargetSampleCount() 写进列号余 0 的纹素，把 GetRenderTargetSamplePosition(1)
 * 的 x、y 位模式写进余 1、余 2 的纹素。D3D11.3 功能规范 3.5.6.2 只规定强制采样数下的
 * 覆盖与按采样序号的插值取强制样式，没有规定这两个查询的回答；参照设备 WARP 回答
 * SampleDesc.Count 的采样数与样式：采样数为 1，1 号采样超出范围，位置为 (0, 0)。
 * 判定：两侧逐纹素相同，两侧余 0 列的每个纹素都等于 SampleDesc.Count，余 1、余 2 列的
 * 每个纹素按浮点都等于 0。强制采样数 c 只决定哪些像素被着色，不改这两个查询。 */
static void
d12p_fl_item_sampleinfo(unsigned idx, ID3D12Device *dev, ID3D12Device *ref, unsigned forced)
{
   /* 管线状态的 SampleDesc.Count；查询的期望取它，不取强制采样数 */
   const unsigned samples = 1u;
   D12P_FL_SIDE side;
   unsigned got[D12P_FL_PIXELS], warp[D12P_FL_PIXELS];
   char test[64];
   char why[256] = "";
   int ok = 1;

   snprintf(test, sizeof(test), "fsc_sampleinfo_%u", forced);
   memset(&side, 0, sizeof(side));
   side.idx = idx;
   side.test = test;
   side.name = "driver";
   if (!d12p_fl_scene_cov_uav(&side, dev, "fl_full_vs", "fl_sampleinfo_ps", forced, samples, got)) {
      snprintf(why, sizeof(why), "forced=%u driver scene failed", forced);
      ok = 0;
   }
   if (ok) {
      side.name = "warp";
      if (!d12p_fl_scene_cov_uav(&side, ref, "fl_full_vs", "fl_sampleinfo_ps", forced, samples, warp)) {
         snprintf(why, sizeof(why), "forced=%u warp scene failed", forced);
         ok = 0;
      }
   }
   if (ok) {
      float dx, dy, wx, wy;

      /* 第 0 行的 0、1、2 列分别是采样数与 1 号采样位置的 x、y */
      memcpy(&dx, &got[1], sizeof(dx));
      memcpy(&dy, &got[2], sizeof(dy));
      memcpy(&wx, &warp[1], sizeof(wx));
      memcpy(&wy, &warp[2], sizeof(wy));
      printf("D12P-FL a%u test=%s readings ForcedSampleCount=%u driver_count=%u driver_pos1=(%.6f,%.6f)"
             " warp_count=%u warp_pos1=(%.6f,%.6f) want_count=%u want_pos1=(0.000000,0.000000)\n", idx, test,
             forced, got[0], (double)dx, (double)dy, warp[0], (double)wx, (double)wy, samples);
      if (d12p_fl_report_same(&side, got, warp, 0, why, sizeof(why)) == 0) {
         for (unsigned i = 0; i < D12P_FL_PIXELS && why[0] == '\0'; i++) {
            const unsigned col = (i % D12P_FL_SIZE) % 3u;
            float gf, wf;

            if (col == 0u) {
               if (got[i] == samples && warp[i] == samples)
                  continue;
               printf("D12P-FL a%u test=%s count_check x=%u y=%u driver=%u warp=%u want=%u\n", idx, test,
                      i % D12P_FL_SIZE, i / D12P_FL_SIZE, got[i], warp[i], samples);
               snprintf(why, sizeof(why), "count x=%u y=%u driver=%u warp=%u want=%u", i % D12P_FL_SIZE,
                        i / D12P_FL_SIZE, got[i], warp[i], samples);
               continue;
            }
            memcpy(&gf, &got[i], sizeof(gf));
            memcpy(&wf, &warp[i], sizeof(wf));
            if (gf == 0.0f && wf == 0.0f)
               continue;
            printf("D12P-FL a%u test=%s pos_check x=%u y=%u axis=%c driver=0x%08x warp=0x%08x want=0.0\n", idx,
                   test, i % D12P_FL_SIZE, i / D12P_FL_SIZE, col == 1u ? 'x' : 'y', got[i], warp[i]);
            snprintf(why, sizeof(why), "pos x=%u y=%u axis=%c driver=0x%08x warp=0x%08x want=0.0",
                     i % D12P_FL_SIZE, i / D12P_FL_SIZE, col == 1u ? 'x' : 'y', got[i], warp[i]);
         }
      }
      ok = why[0] == '\0';
   }
   d12p_test(test, ok, why);
}

/* 需要 11_1 的档跳过：写清字段与取值，以及设备的等级 */
static void
d12p_fl_skip_level(const char *test, unsigned idx, const char *field, unsigned value, unsigned level)
{
   char reason[128];

   snprintf(reason, sizeof(reason), "%s=%u level=0x%x needs 11_1", field, value, level);
   d12p_test_skip(test, idx, reason);
}

/* 1082 的掩码位号：采样数按 log2 排位（1 → 0 号位，4 → 2 号位，16 → 4 号位） */
static unsigned
d12p_fl_count_bit(unsigned count)
{
   unsigned bit = 0;

   while ((1u << bit) < count)
      bit++;
   return bit;
}

/* 无输出渲染的采样数不在 1082 的回答里：运行时在建管线状态之前就拒绝，写清字段与两个值。
 * 1082 的掩码按 log2(采样数) 排位：0 号位是 1 个采样，2 号位是 4 个，4 号位是 16 个。 */
static void
d12p_fl_skip_mask(const char *test, unsigned idx, unsigned count, unsigned mask)
{
   char reason[128];

   snprintf(reason, sizeof(reason), "SampleDesc.Count=%u log2_bit=%u mask_1082=0x%x", count,
            d12p_fl_count_bit(count), mask);
   d12p_test_skip(test, idx, reason);
}

/* 整组绘制子测试跳过时按这个次序逐项打 SKIP */
static const char *const d12p_fl_draw_tests[] = {
   "fl_logicop",      "tir_cov_4",       "tir_cov_8",        "tir_cov_16",
   "fsc1_msaa",       "uavonly_fsc_0",   "uavonly_fsc_1",    "uavonly_fsc_4",
   "uavonly_fsc_8",   "uavonly_fsc_16",  "noout_samples_4",  "noout_samples_8",
   "noout_samples_16", "fsc_sampleinfo_4", "fsc_sampleinfo_8", "fsc_sampleinfo_16",
};

/* 绘制子测试的入口：建绘制的设备、取 WARP 参照设备，按等级与 1082 的回答决定每项的
 * 跳过，其余逐项运行。 */
static void
d12p_fl_draw_run(PfnD3D12CreateDevice create12, unsigned idx, IUnknown *adapter)
{
   static const unsigned tir_counts[3] = { 4, 8, 16 };
   static const unsigned uav_counts[5] = { 0, 1, 4, 8, 16 };
   static const unsigned noout_counts[3] = { 4, 8, 16 };
   static const unsigned info_counts[3] = { 4, 8, 16 };
   const unsigned ntest = (unsigned)(sizeof(d12p_fl_draw_tests) / sizeof(d12p_fl_draw_tests[0]));
   D12P_DLLNOTES notes;
   ID3D12Device *dev = NULL;
   ID3D12Device *ref;
   D3D12_FEATURE_DATA_D3D12_OPTIONS19 o19;
   unsigned level, mask1082 = 0;
   HRESULT hr11, hr0 = S_OK, hr_opt;
   int need11_1;
   char test[64];
   char why[192];

   hr11 = d12p_create12(create12, adapter, (unsigned)D3D_FEATURE_LEVEL_11_1, &notes, &dev, NULL);
   level = (unsigned)D3D_FEATURE_LEVEL_11_1;
   if (dev == NULL) {
      level = (unsigned)D3D_FEATURE_LEVEL_11_0;
      hr0 = d12p_create12(create12, adapter, level, &notes, &dev, NULL);
   }
   printf("D12P-FL a%u stage=draw_device requested=0x%x hr=0x%08lx requested=0x%x hr=0x%08lx\n", idx,
          (unsigned)D3D_FEATURE_LEVEL_11_1, (unsigned long)hr11, (unsigned)D3D_FEATURE_LEVEL_11_0,
          (unsigned long)hr0);
   if (dev == NULL) {
      snprintf(why, sizeof(why), "draw_device hr=0x%08lx", (unsigned long)(FAILED(hr11) ? hr11 : hr0));
      for (unsigned t = 0; t < ntest; t++)
         d12p_test_skip(d12p_fl_draw_tests[t], idx, why);
      return;
   }
   ref = d12p_fl_ref_device(create12);
   memset(&o19, 0, sizeof(o19));
   hr_opt = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS19, &o19, sizeof(o19));
   if (SUCCEEDED(hr_opt))
      mask1082 = o19.SupportedSampleCountsWithNoOutputs;
   printf("D12P-FL a%u stage=draw_device level=0x%x reference=%s feature=OPTIONS19 hr=0x%08lx"
          " SupportedSampleCountsWithNoOutputs=0x%x\n",
          idx, level, ref != NULL ? "present" : "null", (unsigned long)hr_opt, mask1082);
   if (ref == NULL) {
      for (unsigned t = 0; t < ntest; t++)
         d12p_test_skip(d12p_fl_draw_tests[t], idx, d12p_fl_ref_why);
      dev->lpVtbl->Release(dev);
      return;
   }
   need11_1 = level >= (unsigned)D3D_FEATURE_LEVEL_11_1;

   d12p_fl_item_logicop(idx, dev, ref);
   for (unsigned n = 0; n < 3; n++) {
      snprintf(test, sizeof(test), "tir_cov_%u", tir_counts[n]);
      if (tir_counts[n] == 16u && !need11_1)
         d12p_fl_skip_level(test, idx, "ForcedSampleCount", tir_counts[n], level);
      else
         d12p_fl_item_cov_rt(idx, dev, ref, tir_counts[n]);
   }
   if (need11_1)
      d12p_fl_item_fsc1(idx, dev, ref);
   else
      d12p_fl_skip_level("fsc1_msaa", idx, "ForcedSampleCount", 1u, level);
   for (unsigned n = 0; n < 5; n++) {
      const unsigned f = uav_counts[n];

      snprintf(test, sizeof(test), "uavonly_fsc_%u", f);
      if (f == 16u && !need11_1)
         d12p_fl_skip_level(test, idx, "ForcedSampleCount", f, level);
      else
         d12p_fl_item_cov_uav(idx, dev, ref, test, f, 1u, f > 1u ? f : 1u);
   }
   for (unsigned n = 0; n < 3; n++) {
      const unsigned c = noout_counts[n];

      snprintf(test, sizeof(test), "noout_samples_%u", c);
      if ((mask1082 & (1u << d12p_fl_count_bit(c))) == 0u)
         d12p_fl_skip_mask(test, idx, c, mask1082);
      else
         d12p_fl_item_cov_uav(idx, dev, ref, test, 0u, c, c);
   }
   /* 与 uavonly_fsc_16 相同：强制采样数 16 要 11_1 的设备 */
   for (unsigned n = 0; n < 3; n++) {
      const unsigned c = info_counts[n];

      snprintf(test, sizeof(test), "fsc_sampleinfo_%u", c);
      if (c == 16u && !need11_1)
         d12p_fl_skip_level(test, idx, "ForcedSampleCount", c, level);
      else
         d12p_fl_item_sampleinfo(idx, dev, ref, c);
   }
   dev->lpVtbl->Release(dev);
}

static void
d12p_fl_run(PfnD3D12CreateDevice create12)
{
   static const unsigned logic_formats[] = { 3, 7, 12, 17, 25, 30, 36, 42, 50, 57, 62 };
   static const unsigned uav_formats[] = { 2, 3, 4, 10, 12, 14, 28, 30, 32, 41, 42, 43, 54, 57, 59, 61, 62, 64 };
   static const unsigned forced_counts[] = { 1, 4, 8, 16 };
   static const unsigned noout_counts[] = { 4, 8, 16 };
   unsigned expected;
   int given, targets = 0;

   if (!d12p_fl_expect(&expected, &given))
      return;
   const int judge = given ? expected >= (unsigned)D3D_FEATURE_LEVEL_11_1 : g_warp;
   for (unsigned i = 0; i < g_nad; i++) {
      const unsigned idx = i + 1u;
      D12P_DLLNOTES notes;
      ID3D12Device *dev = NULL;
      unsigned level = D3D_FEATURE_LEVEL_11_0;
      char why[192];

      if (!g_warp && g_ad[i].software)
         continue;
      if (g_vluid_given && ((unsigned)g_ad[i].luid.HighPart != g_vluid_hi || g_ad[i].luid.LowPart != g_vluid_lo))
         continue;
      targets++;
      HRESULT hr = d12p_create12(create12, (IUnknown *)g_ad[i].dxgi, level, &notes, &dev, NULL);
      printf("D12P-FL a%u stage=device requested=0x%x hr=0x%08lx\n", idx, level, (unsigned long)hr);
      if (dev == NULL) {
         level = D3D_FEATURE_LEVEL_1_0_CORE;
         hr = d12p_create12(create12, (IUnknown *)g_ad[i].dxgi, level, &notes, &dev, NULL);
         printf("D12P-FL a%u stage=device requested=0x%x hr=0x%08lx\n", idx, level, (unsigned long)hr);
      }
      if (hr != S_OK || dev == NULL) {
         snprintf(why, sizeof(why), "a%u stage=device requested=0x%x hr=0x%08lx", idx, level, (unsigned long)hr);
         d12p_test("fl_device", 0, why);
         if (dev != NULL)
            dev->lpVtbl->Release(dev);
         continue;
      }
      d12p_fl_query_levels(idx, dev, expected, given);
      d12p_fl_options(idx, dev);
      d12p_fl_formats(idx, dev, "fl_fmt_logicop", logic_formats,
                      (unsigned)(sizeof(logic_formats) / sizeof(logic_formats[0])),
                      D3D12_FORMAT_SUPPORT2_OUTPUT_MERGER_LOGIC_OP, "OUTPUT_MERGER_LOGIC_OP");
      d12p_fl_formats(idx, dev, "fl_fmt_uavload", uav_formats,
                      (unsigned)(sizeof(uav_formats) / sizeof(uav_formats[0])),
                      D3D12_FORMAT_SUPPORT2_UAV_TYPED_LOAD, "UAV_TYPED_LOAD");
      d12p_fl_pso(create12, idx, level, &dev, "fl_pso_logicop", 0, 1, 0, 1, judge);
      for (unsigned n = 0; n < (unsigned)(sizeof(forced_counts) / sizeof(forced_counts[0])); n++) {
         char test[64];
         snprintf(test, sizeof(test), "fl_pso_fsc_%u", forced_counts[n]);
         d12p_fl_pso(create12, idx, level, &dev, test, forced_counts[n], 1, 0, 0, judge);
         if (forced_counts[n] == 1)
            d12p_fl_pso(create12, idx, level, &dev, "fl_pso_fsc_1_msaa4", 1, 4, 0, 0, judge);
         snprintf(test, sizeof(test), "fl_pso_uavonly_%u", forced_counts[n]);
         d12p_fl_pso(create12, idx, level, &dev, test, forced_counts[n], 1, 1, 0, judge);
      }
      for (unsigned n = 0; n < (unsigned)(sizeof(noout_counts) / sizeof(noout_counts[0])); n++) {
         char test[64];
         snprintf(test, sizeof(test), "fl_pso_noout_%u", noout_counts[n]);
         d12p_fl_pso(create12, idx, level, &dev, test, 0, noout_counts[n], 1, 0, judge);
      }
      /* 绘制子测试另建一台设备，本台在它们之前释放 */
      if (dev != NULL)
         dev->lpVtbl->Release(dev);
      dev = NULL;
      d12p_fl_draw_run(create12, idx, (IUnknown *)g_ad[i].dxgi);
   }
   d12p_fl_ref_close();
   if (!targets)
      d12p_test("fl_adapter", 0, "no matching hardware/WARP adapter for the requested LUID");
}

#endif
