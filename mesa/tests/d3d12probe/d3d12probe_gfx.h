/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_gfx.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-TEST-PGFX
 *
 * d3d12probe 的 -gfx 组（文档 docs\d3d12\testing\probe-graphics\）。
 *
 * 本文件由 d3d12probe.c 在共用的小工具与 d3d12probe_pso.h 之后包含一次，不单独编译。
 * 用那里的判定（d12p_test）、进程用量（d12p_proc_usage）、建设备（d12p_create12）、
 * 能力查询（d12p_devcaps、d12p_caps_line、d12p_caps_core_only）与空根签名的建立
 * （d12p_pso_fill_empty、d12p_pso_open_rs）。
 *
 * 与其它组不同，本组不能用 d12p_run_group：那个运行器把设备建在 1_0_CORE 上，而运行时
 * 在核心级设备上拒绝一切图形对象（见 probe-compute 的"核心级设备上运行时多出的校验"），
 * 图形管线状态只能在 11_0 及以上的设备上建。因此本文件带一份 11_0 的运行器
 * （d12p_gfx_run_group），-gfx、-draw 与 -gsh 三组共用：设备建在 11_0 上；适配器最高只到
 * 核心级、或给了 -core 时整组打 SKIP 并写 reason=core_level；设备被移除后按同一适配器
 * 重建，每个子测试开始前查 GetDeviceRemovedReason，与 d12p_run_group 的换设备规则相同。
 * 拒绝项另在每一项开始前换一台新设备（d12p_gfx_reject_device），-gsh 的拒绝项同样经它。
 * 建根签名、建图形管线状态与打印明细行的三个函数（d12p_gfx_create、d12p_gfx_rs_line、
 * d12p_gfx_pso_line）也由 -gsh 的管线子测试共用，行前缀由调用方给出。
 *
 * 子测试只建管线状态：不绘制、不建窗口、不建队列、不提交命令，建完即拆。
 *   gfx_internal 照运行时在 11_0 设备上建内部图形管线用的参数建一份：空根签名（1.2 版、
 *                0 个参数、0 个静态采样器）、没有输入的顶点着色器（只输出 SV_Position）、
 *                三种缺省状态、SampleMask 为 0、点拓扑、没有渲染目标与深度、SampleDesc 为
 *                1/0、NodeMask 为 1、没有输入布局。须建成且设备未移除。
 *   gfx_vs_ps    顶点加常量颜色像素，一个 R8G8B8A8_UNORM 渲染目标，三角拓扑。
 *   gfx_input    两元素输入布局（POSITION 在输入槽 0、R32G32B32_FLOAT；TEXCOORD 在输入槽
 *                1、R32G32_FLOAT，偏移为 APPEND_ALIGNED_ELEMENT），像素读插值后的 TEXCOORD。
 *                这份的根签名带输入汇编的标志；像素同时声明 SV_Position，因为运行时的
 *                阶段链接按输入寄存器与顶点输出的寄存器对位，顶点的用户在寄存器 1、像素的
 *                用户在寄存器 0，两边声明同样的系统值才能对上（电脑上 WARP 实测，
 *                只声明 TEXCOORD 时运行时回 E_INVALIDARG）。
 *   gfx_states   三份管线状态各建一次：独立混合加两种非双源混合；线框加正面剔除加深度
 *                偏移；深度只读加模板正反面不同。
 *   gfx_reject   带几何着色器、读 SV_RenderTargetArrayIndex 的像素着色器、不受支持的渲染
 *                目标格式各一次，每项在一台新设备上运行：驱动拒绝管线状态时，不论返回
 *                E_INVALIDARG 还是 E_NOTIMPL，运行时都移除设备。本项只核对调用返回、打印
 *                hr 与设备状态（removed），返回码按适配器比对（期望表见 README.md），不把
 *                WARP 与本驱动上不同的返回码、也不把拒绝之后的设备移除判成失败。
 *   gfx_loop     gfx_vs_ps 的一份预热加 n 次建拆（缺省 200，-gfxloop 改），在循环前、预热后与
 *                第 1、10、50、100 次、此后每 200 次与最后一次之后打印句柄数、线程数、私有字节数、
 *                按类型的句柄差与新出现的线程（起始地址所在的模块）。第 10 次之后句柄数至多在
 *                一段读数之间创新高为通过（前 10 次内的增长算预热，只打印）；私有字节数只打印，
 *                不判定（同组第一次建管线状态时的缓存会让它抖动）。
 *
 * 建不成设备时整组打 SKIP 与建设备的 hr；适配器最高只到核心级时打 SKIP 并写
 * reason=core_level。两种情况都不计入 RESULT 的 pass 与 fail。着色器字节是 DXBC 容器全文
 * （d3d12probe_gfx_dxil.h），接口收容器。根签名、管线状态与输入布局建完即拆。
 */
#ifndef D12PROBE_GFX_H
#define D12PROBE_GFX_H

#include "d3d12probe_gfx_dxil.h"

/* gfx_loop 的建拆次数：缺省 200，与其它组相同；main 按 -gfxloop <n> 改为 n（1～1000） */
static unsigned d12p_gfx_loop_n = 200;

/* ---- 着色器容器 ------------------------------------------------------------ */

static const struct d12p_pso_dxil *
d12p_gfx_find(const char *name)
{
   for (unsigned i = 0; i < d12p_gfx_dxil_count; i++) {
      if (strcmp(d12p_gfx_dxil_table[i].name, name) == 0)
         return &d12p_gfx_dxil_table[i];
   }
   return NULL;
}

/* ---- 三种状态对象的缺省描述 ------------------------------------------------
 * D3D12 没有给出整份缺省描述，这里取 SDK 的 D3D12_DEFAULT_* 各项（d3dx12.h 的
 * CD3DX12_BLEND_DESC 等的缺省值）：混合全关，光栅化实心、背面剔除、深度裁剪开，
 * 深度比较 LESS、写全、模板关。 */
static void
d12p_gfx_default_blend(D3D12_BLEND_DESC *d)
{
   memset(d, 0, sizeof(*d));
   d->AlphaToCoverageEnable = FALSE;
   d->IndependentBlendEnable = FALSE;
   for (unsigned i = 0; i < 8; i++) {
      d->RenderTarget[i].BlendEnable = FALSE;
      d->RenderTarget[i].LogicOpEnable = FALSE;
      d->RenderTarget[i].SrcBlend = D3D12_BLEND_ONE;
      d->RenderTarget[i].DestBlend = D3D12_BLEND_ZERO;
      d->RenderTarget[i].BlendOp = D3D12_BLEND_OP_ADD;
      d->RenderTarget[i].SrcBlendAlpha = D3D12_BLEND_ONE;
      d->RenderTarget[i].DestBlendAlpha = D3D12_BLEND_ZERO;
      d->RenderTarget[i].BlendOpAlpha = D3D12_BLEND_OP_ADD;
      d->RenderTarget[i].LogicOp = D3D12_LOGIC_OP_NOOP;
      d->RenderTarget[i].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
   }
}

static void
d12p_gfx_default_rasterizer(D3D12_RASTERIZER_DESC *d)
{
   memset(d, 0, sizeof(*d));
   d->FillMode = D3D12_FILL_MODE_SOLID;
   d->CullMode = D3D12_CULL_MODE_BACK;
   d->FrontCounterClockwise = FALSE;
   d->DepthBias = 0;
   d->DepthBiasClamp = 0.0f;
   d->SlopeScaledDepthBias = 0.0f;
   d->DepthClipEnable = TRUE;
   d->MultisampleEnable = FALSE;
   d->AntialiasedLineEnable = FALSE;
   d->ForcedSampleCount = 0;
   d->ConservativeRaster = D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF;
}

static void
d12p_gfx_default_depth_stencil(D3D12_DEPTH_STENCIL_DESC *d)
{
   memset(d, 0, sizeof(*d));
   d->DepthEnable = TRUE;
   d->DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
   d->DepthFunc = D3D12_COMPARISON_FUNC_LESS;
   d->StencilEnable = FALSE;
   d->StencilReadMask = D3D12_DEFAULT_STENCIL_READ_MASK;
   d->StencilWriteMask = D3D12_DEFAULT_STENCIL_WRITE_MASK;
   d->FrontFace.StencilFailOp = D3D12_STENCIL_OP_KEEP;
   d->FrontFace.StencilDepthFailOp = D3D12_STENCIL_OP_KEEP;
   d->FrontFace.StencilPassOp = D3D12_STENCIL_OP_KEEP;
   d->FrontFace.StencilFunc = D3D12_COMPARISON_FUNC_ALWAYS;
   d->BackFace = d->FrontFace;
}

/* ---- 一份图形管线状态的参数与建立 ------------------------------------------ */

typedef struct D12P_GFX_DESC {
   const struct d12p_pso_dxil *vs;
   const struct d12p_pso_dxil *ps;
   const struct d12p_pso_dxil *gs;
   const D3D12_BLEND_DESC *blend;
   const D3D12_RASTERIZER_DESC *rast;
   const D3D12_DEPTH_STENCIL_DESC *ds;
   UINT sample_mask;
   D3D12_PRIMITIVE_TOPOLOGY_TYPE topo;
   unsigned nrt;
   const DXGI_FORMAT *rtv;
   DXGI_FORMAT dsv;
   unsigned node_mask;
   const D3D12_INPUT_LAYOUT_DESC *layout;
   unsigned sample_count; /* SampleDesc.Count；0 按 1 */
} D12P_GFX_DESC;

/* -gfx 与 -draw 明细行的前缀；-gsh 的管线子测试给自己的前缀 */
#define D12P_GFX_TAG "D12P-GFX"

/* 按参数建一份图形管线状态。没给出的阶段、输入布局与渲染目标都为空：外壳、域、几何、
 * 网格、放大五个句柄里只有 gs 可能非空，库引用、视图实例化、缓存与标志位都为 0。 */
static HRESULT
d12p_gfx_create(ID3D12Device *dev, ID3D12RootSignature *rs, const D12P_GFX_DESC *p, ID3D12PipelineState **pso)
{
   D3D12_GRAPHICS_PIPELINE_STATE_DESC desc;

   *pso = NULL;
   memset(&desc, 0, sizeof(desc));
   desc.pRootSignature = rs;
   if (p->vs != NULL) {
      desc.VS.pShaderBytecode = p->vs->bytes;
      desc.VS.BytecodeLength = p->vs->size;
   }
   if (p->ps != NULL) {
      desc.PS.pShaderBytecode = p->ps->bytes;
      desc.PS.BytecodeLength = p->ps->size;
   }
   if (p->gs != NULL) {
      desc.GS.pShaderBytecode = p->gs->bytes;
      desc.GS.BytecodeLength = p->gs->size;
   }
   d12p_gfx_default_blend(&desc.BlendState);
   d12p_gfx_default_rasterizer(&desc.RasterizerState);
   d12p_gfx_default_depth_stencil(&desc.DepthStencilState);
   if (p->blend != NULL)
      desc.BlendState = *p->blend;
   if (p->rast != NULL)
      desc.RasterizerState = *p->rast;
   if (p->ds != NULL)
      desc.DepthStencilState = *p->ds;
   desc.SampleMask = p->sample_mask;
   desc.IBStripCutValue = D3D12_INDEX_BUFFER_STRIP_CUT_VALUE_DISABLED;
   desc.PrimitiveTopologyType = p->topo;
   desc.NumRenderTargets = p->nrt;
   for (unsigned i = 0; i < p->nrt && i < 8; i++)
      desc.RTVFormats[i] = p->rtv[i];
   desc.DSVFormat = p->dsv;
   desc.SampleDesc.Count = p->sample_count != 0u ? p->sample_count : 1u;
   desc.SampleDesc.Quality = 0;
   desc.NodeMask = p->node_mask;
   if (p->layout != NULL)
      desc.InputLayout = *p->layout;
   desc.Flags = D3D12_PIPELINE_STATE_FLAG_NONE;
   return dev->lpVtbl->CreateGraphicsPipelineState(dev, &desc, &IID_ID3D12PipelineState, (void **)pso);
}

/* 顶点着色器读应用提供的顶点数据时，根签名必须带 ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT
 * 标志：运行时在建管线状态时核对，缺这个标志回 E_INVALIDARG（电脑上 WARP 实测，运行时
 * 的校验信息为 "uses input-assembler, but the root signature does not have the
 * D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT flag set"）。版本与参数
 * 个数取与运行时相同的 1.2 版与 0 个参数，只多这个标志。 */
static void
d12p_gfx_fill_ia_rs(D3D12_VERSIONED_ROOT_SIGNATURE_DESC *ver)
{
   d12p_pso_fill_empty(ver);
   ver->Desc_1_2.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
}

/* 建根签名并打印明细行（行前缀为 tag）。失败时把一步与 hr 写进 why。返回 1 = 建成。 */
static int
d12p_gfx_rs_line(const char *tag, unsigned idx, const char *test, const char *item, ID3D12Device *dev,
                 const D3D12_VERSIONED_ROOT_SIGNATURE_DESC *ver, ID3D12RootSignature **rs, char *why, size_t why_sz)
{
   const char *stage = "rs";
   const HRESULT hr = d12p_pso_open_rs(dev, ver, rs, &stage);

   printf("%s a%u test=%s", tag, idx, test);
   if (item != NULL)
      printf(" item=%s", item);
   printf(" stage=%s hr=0x%08lx\n", stage, (unsigned long)hr);
   if (FAILED(hr) || *rs == NULL) {
      if (why[0] == '\0')
         snprintf(why, why_sz, "stage=%s hr=0x%08lx", stage, (unsigned long)hr);
      return 0;
   }
   return 1;
}

/* 建一份图形管线状态并打印明细行（行前缀为 tag），行里写阶段名、hr 与建完之后的设备状态。
 * tolerate_removed 为 1 时建成之后设备被移除也不算失败。其余失败写进 why。
 * expect_reject 为 1 时这一项是拒绝项：只核对调用返回并打印 hr 与设备状态，返回失败、
 * 没给对象、设备被移除都算完成，不写 why（返回码的取舍由适配器比对，期望表见 README.md）。 */
static int
d12p_gfx_pso_line(const char *tag, unsigned idx, const char *test, const char *item, ID3D12Device *dev,
                  ID3D12RootSignature *rs, const D12P_GFX_DESC *p, int tolerate_removed, int expect_reject, char *why,
                  size_t why_sz)
{
   ID3D12PipelineState *pso = NULL;
   HRESULT hr = d12p_gfx_create(dev, rs, p, &pso);
   const HRESULT removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   char msg[256];

   printf("%s a%u test=%s", tag, idx, test);
   if (item != NULL)
      printf(" item=%s", item);
   printf(" shader=%s", p->vs != NULL ? p->vs->name : "-");
   if (p->ps != NULL)
      printf(",%s", p->ps->name);
   if (p->gs != NULL)
      printf(",%s", p->gs->name);
   printf(" stage=pso hr=0x%08lx removed=0x%08lx\n", (unsigned long)hr, (unsigned long)removed);

   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (expect_reject)
      return 1; /* 拒绝项到打印完 hr 与设备状态即完成，成败看返回值由适配器比对 */
   if (SUCCEEDED(hr) && pso == NULL)
      hr = E_FAIL; /* 接口承诺成功却不给对象：按探针自身的错误记失败 */
   if (FAILED(hr) || pso == NULL) {
      snprintf(msg, sizeof(msg), "item=%s stage=pso hr=0x%08lx removed=0x%08lx", item != NULL ? item : "-",
               (unsigned long)hr, (unsigned long)removed);
      if (why[0] == '\0')
         snprintf(why, why_sz, "%s", msg);
      return 0;
   }
   if (removed != S_OK && !tolerate_removed) {
      snprintf(msg, sizeof(msg), "item=%s device removed=0x%08lx", item != NULL ? item : "-", (unsigned long)removed);
      if (why[0] == '\0')
         snprintf(why, why_sz, "%s", msg);
      return 0;
   }
   return 1;
}

/* 整组 SKIP：所运行分组自己的每个子测试一行，不判定、不计数。reason 不为空时写在行末
 * （如 "reason=core_level"）。子测试名取 group 的子测试表，用这个运行器的各组共用；分组的
 * gate 也用它写自己的跳过原因。 */
static void
d12p_gfx_skip_all(unsigned idx, unsigned long hr, const char *reason, const D12P_GROUP *group)
{
   for (unsigned t = 0; t < group->n; t++) {
      if (reason != NULL)
         printf("TEST %-12s SKIP a%u hr=0x%08lx %s\n", group->tests[t].name, idx, hr, reason);
      else
         printf("TEST %-12s SKIP a%u hr=0x%08lx\n", group->tests[t].name, idx, hr);
   }
}

/* 换设备。force 为 0 时只在设备被移除（或还没有设备）时换，规则与 d12p_group_device
 * 相同；force 为 1 时设备完好也换（gfx_reject 的每一项各用一台新设备）。旧设备被移除
 * 时先写一行原因；释放旧设备后按同一适配器重建 11_0 设备，写一行 recreated（refs 是
 * 释放旧设备时剩下的引用数，为 0 才说明新设备不是旧设备的同一个对象），并重查能力。
 * D3D12 每个适配器只有一台设备对象，旧设备的引用没有放完时"重建"拿到的仍是旧设备。
 * 返回 1 = 有可用的设备；0 = 换不出，原因写进 why。 */
static int
d12p_gfx_renew_device(PfnD3D12CreateDevice create12, unsigned idx, D12P_CTX *ctx, ID3D12Device **dev,
                      const char *prev, const char *next, int force, char *why, size_t why_sz)
{
   char refs_txt[16] = "-";

   if (*dev != NULL) {
      const HRESULT removed = (*dev)->lpVtbl->GetDeviceRemovedReason(*dev);

      if (removed == S_OK && !force)
         return 1;
      if (removed != S_OK)
         printf("D12P-DEV a%u device removed by %s reason=0x%08lx\n", idx, prev, (unsigned long)removed);
      snprintf(refs_txt, sizeof(refs_txt), "%lu", (unsigned long)(*dev)->lpVtbl->Release(*dev));
      *dev = NULL;
   }

   const unsigned long long t0 = d12p_ticks();
   HRESULT hr = create12((IUnknown *)ctx->dxgi, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)dev);
   const unsigned long long us = d12p_us_since(t0);
   HRESULT removed = S_OK;

   if (SUCCEEDED(hr) && *dev != NULL)
      removed = (*dev)->lpVtbl->GetDeviceRemovedReason(*dev);
   else if (SUCCEEDED(hr))
      hr = E_FAIL;
   printf("D12P-DEV a%u device recreated for %s refs=%s fl=11_0 hr=0x%08lx removed=0x%08lx us=%llu\n", idx, next,
          refs_txt, (unsigned long)hr, (unsigned long)removed, us);
   if (FAILED(hr) || removed != S_OK) {
      if (*dev != NULL)
         (*dev)->lpVtbl->Release(*dev);
      *dev = NULL;
      snprintf(why, why_sz, "no usable device after %s: recreate hr=0x%08lx removed=0x%08lx", prev,
               (unsigned long)hr, (unsigned long)removed);
      return 0;
   }
   d12p_devcaps(*dev, &ctx->caps);
   d12p_caps_line(idx, &ctx->caps);
   return 1;
}

/* 子测试 next 开始前核对设备：被移除时换新设备，换不出时这个子测试记失败。 */
static int
d12p_gfx_ensure_device(PfnD3D12CreateDevice create12, unsigned idx, D12P_CTX *ctx, ID3D12Device **dev,
                       const char *prev, const char *next)
{
   char why[168];

   if (d12p_gfx_renew_device(create12, idx, ctx, dev, prev, next, 0, why, sizeof(why)))
      return 1;
   d12p_test(next, 0, why);
   return 0;
}

/* 运行器正在用的设备与建设备所需的参数。只在 d12p_gfx_run_group 运行一个子测试期间
 * 有效。gfx_reject 经这里把运行器手里的设备换成新设备；运行器在下一个子测试开始时
 * 从同一处取回，照常核对与释放。 */
static struct {
   PfnD3D12CreateDevice create12;
   D12P_CTX *ctx;
   ID3D12Device **dev;
} d12p_gfx_runner;

/* ---- 子测试 ---------------------------------------------------------------- */

/* 运行时在 11_0 设备上建的内部图形管线：空根签名、只有顶点着色器、三种缺省状态、
 * SampleMask 为 0、点拓扑、没有渲染目标与深度、SampleDesc 为 1/0、NodeMask 为 1、
 * 没有输入布局。这是本组第一条必须建成的管线，建成之后设备未移除为通过。 */
static void
d12p_gfx_internal(unsigned idx, ID3D12Device *dev)
{
   const struct d12p_pso_dxil *vs = d12p_gfx_find("gfx_internal_vs");
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12RootSignature *rs = NULL;
   D12P_GFX_DESC p;
   char why[192] = "";

   if (!d12p_pso_container_ok(vs)) {
      printf("D12P-GFX a%u test=gfx_internal shader=gfx_internal_vs stage=container hr=0x%08lx\n", idx,
             (unsigned long)E_FAIL);
      d12p_test("gfx_internal", 0, "shader=gfx_internal_vs container is not DXBC");
      return;
   }
   d12p_pso_fill_empty(&ver);
   if (d12p_gfx_rs_line(D12P_GFX_TAG, idx, "gfx_internal", NULL, dev, &ver, &rs, why, sizeof(why))) {
      memset(&p, 0, sizeof(p));
      p.vs = vs;
      p.sample_mask = 0;
      p.topo = D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT;
      p.nrt = 0;
      p.dsv = DXGI_FORMAT_UNKNOWN;
      p.node_mask = 1; /* 与运行时的内部图形管线相同；其它子测试用 API 的单 GPU 值 0 */
      p.layout = NULL;
      d12p_gfx_pso_line(D12P_GFX_TAG, idx, "gfx_internal", NULL, dev, rs, &p, 0, 0, why, sizeof(why));
      rs->lpVtbl->Release(rs);
   }
   d12p_test("gfx_internal", why[0] == '\0', why);
}

/* 顶点加常量颜色像素，一个 R8G8B8A8_UNORM 渲染目标，三角拓扑。 */
static void
d12p_gfx_vs_ps(unsigned idx, ID3D12Device *dev)
{
   const struct d12p_pso_dxil *vs = d12p_gfx_find("gfx_internal_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_color_ps");
   static const DXGI_FORMAT rtv[1] = { DXGI_FORMAT_R8G8B8A8_UNORM };
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12RootSignature *rs = NULL;
   D12P_GFX_DESC p;
   char why[192] = "";

   if (!d12p_pso_container_ok(vs) || !d12p_pso_container_ok(ps)) {
      printf("D12P-GFX a%u test=gfx_vs_ps stage=container hr=0x%08lx\n", idx, (unsigned long)E_FAIL);
      d12p_test("gfx_vs_ps", 0, "container is not DXBC");
      return;
   }
   d12p_pso_fill_empty(&ver);
   if (d12p_gfx_rs_line(D12P_GFX_TAG, idx, "gfx_vs_ps", NULL, dev, &ver, &rs, why, sizeof(why))) {
      memset(&p, 0, sizeof(p));
      p.vs = vs;
      p.ps = ps;
      p.sample_mask = 0xFFFFFFFFu;
      p.topo = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
      p.nrt = 1;
      p.rtv = rtv;
      p.dsv = DXGI_FORMAT_UNKNOWN;
      p.node_mask = 0;
      d12p_gfx_pso_line(D12P_GFX_TAG, idx, "gfx_vs_ps", NULL, dev, rs, &p, 0, 0, why, sizeof(why));
      rs->lpVtbl->Release(rs);
   }
   d12p_test("gfx_vs_ps", why[0] == '\0', why);
}

/* 两元素输入布局，像素读插值后的 TEXCOORD。根签名带输入汇编的标志（见
 * d12p_gfx_fill_ia_rs）；像素同时声明 SV_Position，与顶点输出的寄存器对位。 */
static void
d12p_gfx_input(unsigned idx, ID3D12Device *dev)
{
   const struct d12p_pso_dxil *vs = d12p_gfx_find("gfx_input_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_interp_ps");
   static const DXGI_FORMAT rtv[1] = { DXGI_FORMAT_R8G8B8A8_UNORM };
   /* POSITION 在输入槽 0，三个 32 位浮点；TEXCOORD 在输入槽 1，两个 32 位浮点，偏移取
    * APPEND_ALIGNED_ELEMENT（接着同一槽的前一个元素排）。都是每顶点数据。 */
   static const D3D12_INPUT_ELEMENT_DESC elems[2] = {
      { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
      { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 1, D3D12_APPEND_ALIGNED_ELEMENT,
        D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
   };
   const D3D12_INPUT_LAYOUT_DESC layout = { elems, 2 };
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12RootSignature *rs = NULL;
   D12P_GFX_DESC p;
   char why[192] = "";

   if (!d12p_pso_container_ok(vs) || !d12p_pso_container_ok(ps)) {
      printf("D12P-GFX a%u test=gfx_input stage=container hr=0x%08lx\n", idx, (unsigned long)E_FAIL);
      d12p_test("gfx_input", 0, "container is not DXBC");
      return;
   }
   d12p_gfx_fill_ia_rs(&ver);
   if (d12p_gfx_rs_line(D12P_GFX_TAG, idx, "gfx_input", NULL, dev, &ver, &rs, why, sizeof(why))) {
      memset(&p, 0, sizeof(p));
      p.vs = vs;
      p.ps = ps;
      p.sample_mask = 0xFFFFFFFFu;
      p.topo = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
      p.nrt = 1;
      p.rtv = rtv;
      p.dsv = DXGI_FORMAT_UNKNOWN;
      p.node_mask = 0;
      p.layout = &layout;
      d12p_gfx_pso_line(D12P_GFX_TAG, idx, "gfx_input", NULL, dev, rs, &p, 0, 0, why, sizeof(why));
      rs->lpVtbl->Release(rs);
   }
   d12p_test("gfx_input", why[0] == '\0', why);
}

/* 三种状态各建一份管线状态：
 *   blend   独立混合，8 个渲染目标各有自己的混合；第 1、2 个用两种非双源的混合
 *           （源色 + 目的色相加；最小取值的混合运算）。
 *   raster  线框、正面剔除、深度偏移（常数、斜面与截断三项都非 0）。
 *   depth   深度只读（写掩码 0）、模板开且正反面不同的比较与操作；带 D24_UNORM_S8_UINT。 */
static void
d12p_gfx_states(unsigned idx, ID3D12Device *dev)
{
   const struct d12p_pso_dxil *vs = d12p_gfx_find("gfx_internal_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_color_ps");
   static const DXGI_FORMAT rtv[1] = { DXGI_FORMAT_R8G8B8A8_UNORM };
   D3D12_BLEND_DESC blend;
   D3D12_RASTERIZER_DESC rast;
   D3D12_DEPTH_STENCIL_DESC ds;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12RootSignature *rs = NULL;
   D12P_GFX_DESC p;
   char why[192] = "";

   if (!d12p_pso_container_ok(vs) || !d12p_pso_container_ok(ps)) {
      printf("D12P-GFX a%u test=gfx_states stage=container hr=0x%08lx\n", idx, (unsigned long)E_FAIL);
      d12p_test("gfx_states", 0, "container is not DXBC");
      return;
   }
   d12p_pso_fill_empty(&ver);
   if (!d12p_gfx_rs_line(D12P_GFX_TAG, idx, "gfx_states", NULL, dev, &ver, &rs, why, sizeof(why))) {
      d12p_test("gfx_states", 0, why);
      return;
   }

   /* 独立混合 */
   d12p_gfx_default_blend(&blend);
   blend.AlphaToCoverageEnable = FALSE;
   blend.IndependentBlendEnable = TRUE;
   blend.RenderTarget[0].BlendEnable = TRUE;
   blend.RenderTarget[0].SrcBlend = D3D12_BLEND_SRC_ALPHA;
   blend.RenderTarget[0].DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
   blend.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
   blend.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ONE;
   blend.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_ZERO;
   blend.RenderTarget[0].BlendOpAlpha = D3D12_BLEND_OP_ADD;
   blend.RenderTarget[1].BlendEnable = TRUE;
   blend.RenderTarget[1].SrcBlend = D3D12_BLEND_ONE; /* 非双源：源色与目的色相加 */
   blend.RenderTarget[1].DestBlend = D3D12_BLEND_ONE;
   blend.RenderTarget[1].BlendOp = D3D12_BLEND_OP_ADD;
   blend.RenderTarget[1].SrcBlendAlpha = D3D12_BLEND_ONE;
   blend.RenderTarget[1].DestBlendAlpha = D3D12_BLEND_ONE;
   blend.RenderTarget[1].BlendOpAlpha = D3D12_BLEND_OP_MAX;
   blend.RenderTarget[2].BlendEnable = TRUE;
   blend.RenderTarget[2].SrcBlend = D3D12_BLEND_SRC_ALPHA_SAT; /* 非双源：饱和后的源 alpha */
   blend.RenderTarget[2].DestBlend = D3D12_BLEND_ONE;
   blend.RenderTarget[2].BlendOp = D3D12_BLEND_OP_MIN;
   blend.RenderTarget[2].SrcBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
   blend.RenderTarget[2].DestBlendAlpha = D3D12_BLEND_SRC_ALPHA;
   blend.RenderTarget[2].BlendOpAlpha = D3D12_BLEND_OP_ADD;
   memset(&p, 0, sizeof(p));
   p.vs = vs;
   p.ps = ps;
   p.blend = &blend;
   p.sample_mask = 0xFFFFFFFFu;
   p.topo = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
   p.nrt = 1;
   p.rtv = rtv;
   p.dsv = DXGI_FORMAT_UNKNOWN;
   p.node_mask = 0;
   d12p_gfx_pso_line(D12P_GFX_TAG, idx, "gfx_states", "blend", dev, rs, &p, 0, 0, why, sizeof(why));

   /* 线框、正面剔除与深度偏移 */
   d12p_gfx_default_rasterizer(&rast);
   rast.FillMode = D3D12_FILL_MODE_WIREFRAME;
   rast.CullMode = D3D12_CULL_MODE_FRONT;
   rast.DepthBias = 1000;
   rast.DepthBiasClamp = 1.0f;
   rast.SlopeScaledDepthBias = 2.0f;
   memset(&p, 0, sizeof(p));
   p.vs = vs;
   p.ps = ps;
   p.rast = &rast;
   p.sample_mask = 0xFFFFFFFFu;
   p.topo = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
   p.nrt = 1;
   p.rtv = rtv;
   p.dsv = DXGI_FORMAT_D24_UNORM_S8_UINT;
   p.node_mask = 0;
   d12p_gfx_pso_line(D12P_GFX_TAG, idx, "gfx_states", "raster", dev, rs, &p, 0, 0, why, sizeof(why));

   /* 深度只读、模板正反面不同 */
   d12p_gfx_default_depth_stencil(&ds);
   ds.DepthEnable = TRUE;
   ds.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
   ds.DepthFunc = D3D12_COMPARISON_FUNC_GREATER_EQUAL;
   ds.StencilEnable = TRUE;
   ds.StencilReadMask = 0xff;
   ds.StencilWriteMask = 0x7f;
   ds.FrontFace.StencilFailOp = D3D12_STENCIL_OP_KEEP;
   ds.FrontFace.StencilDepthFailOp = D3D12_STENCIL_OP_INCR_SAT;
   ds.FrontFace.StencilPassOp = D3D12_STENCIL_OP_REPLACE;
   ds.FrontFace.StencilFunc = D3D12_COMPARISON_FUNC_ALWAYS;
   ds.BackFace.StencilFailOp = D3D12_STENCIL_OP_ZERO;
   ds.BackFace.StencilDepthFailOp = D3D12_STENCIL_OP_DECR_SAT;
   ds.BackFace.StencilPassOp = D3D12_STENCIL_OP_INVERT;
   ds.BackFace.StencilFunc = D3D12_COMPARISON_FUNC_NOT_EQUAL;
   memset(&p, 0, sizeof(p));
   p.vs = vs;
   p.ps = ps;
   p.ds = &ds;
   p.sample_mask = 0xFFFFFFFFu;
   p.topo = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
   p.nrt = 1;
   p.rtv = rtv;
   p.dsv = DXGI_FORMAT_D24_UNORM_S8_UINT;
   p.node_mask = 0;
   d12p_gfx_pso_line(D12P_GFX_TAG, idx, "gfx_states", "depth", dev, rs, &p, 0, 0, why, sizeof(why));

   rs->lpVtbl->Release(rs);
   d12p_test("gfx_states", why[0] == '\0', why);
}

/* 拒绝项的一项开始前换一台新设备（D12P-DEV 的 recreated 行写出 <子测试名>/<项名>）。驱动
 * 拒绝管线状态时运行时移除设备，不论驱动回的是 E_INVALIDARG 还是 E_NOTIMPL，因此每项各用
 * 一台新设备，前一项的设备移除不影响后一项。只在 d12p_gfx_run_group 运行的子测试里调用。
 * 换不出设备时把原因写进 why，返回 NULL。 */
static ID3D12Device *
d12p_gfx_reject_device(unsigned idx, const char *test, const char *prev, const char *item, char *why, size_t why_sz)
{
   char next[64];
   char msg[168];

   snprintf(next, sizeof(next), "%s/%s", test, item);
   if (!d12p_gfx_renew_device(d12p_gfx_runner.create12, idx, d12p_gfx_runner.ctx, d12p_gfx_runner.dev, prev, next,
                              1, msg, sizeof(msg))) {
      if (why[0] == '\0')
         snprintf(why, why_sz, "item=%s %s", item, msg);
      return NULL;
   }
   return *d12p_gfx_runner.dev;
}

/* 拒绝项：带几何着色器、读 SV_RenderTargetArrayIndex 的像素着色器、不受支持的渲染目标
 * 格式各一次，每项在一台新设备上运行。三项都只核对调用返回、打印 hr 与设备状态
 * （removed）；返回码按适配器比对（期望表见 README.md），不把 WARP 上建成的项判成失败，
 * 也不把本驱动拒绝后运行时移除设备判成失败。运行器交来的设备不用：第一项开始前即换
 * 新设备。第二项不用带 CBV 的像素着色器：图形阶段的资源按根签名映射，带 CBV 的一份
 * 在本驱动上建成，不再代表拒绝；渲染目标数组下标作像素输入本驱动不支持，按输入签名
 * 元数据里的系统值名拒绝并回 E_NOTIMPL。 */
static void
d12p_gfx_reject(unsigned idx, ID3D12Device *runner_dev)
{
   ID3D12Device *dev;
   const struct d12p_pso_dxil *vs = d12p_gfx_find("gfx_internal_vs");
   const struct d12p_pso_dxil *ps_color = d12p_gfx_find("gfx_color_ps");
   const struct d12p_pso_dxil *ps_rta = d12p_gfx_find("gfx_rta_ps");
   const struct d12p_pso_dxil *gs = d12p_gfx_find("gfx_geom_gs");
   static const DXGI_FORMAT rtv[1] = { DXGI_FORMAT_R8G8B8A8_UNORM };
   /* BC1_UNORM（格式 71）是块压缩格式，不能作渲染目标：本驱动对它的格式支持
    * 回答（1002）是 0x4001，没有渲染目标位，建管线状态时按格式特性拒绝。运行时
    * 建管线状态时不按格式支持核对渲染目标格式（电脑上 WARP 实测建成），这一项
    * 因此测的是驱动的拒绝路径。 */
   static const DXGI_FORMAT rtv_bad[1] = { DXGI_FORMAT_BC1_UNORM };
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12RootSignature *rs = NULL;
   D12P_GFX_DESC p;
   char why[224] = "";

   if (!d12p_pso_container_ok(vs) || !d12p_pso_container_ok(ps_color) || !d12p_pso_container_ok(ps_rta) ||
       !d12p_pso_container_ok(gs)) {
      printf("D12P-GFX a%u test=gfx_reject stage=container hr=0x%08lx\n", idx, (unsigned long)E_FAIL);
      d12p_test("gfx_reject", 0, "container is not DXBC");
      return;
   }
   (void)runner_dev;

   /* 1. 带几何着色器。空根签名，三角拓扑，没有渲染目标。 */
   dev = d12p_gfx_reject_device(idx, "gfx_reject", "gfx_reject", "geometry", why, sizeof(why));
   d12p_pso_fill_empty(&ver);
   if (dev != NULL && d12p_gfx_rs_line(D12P_GFX_TAG, idx, "gfx_reject", "geometry", dev, &ver, &rs, why, sizeof(why))) {
      memset(&p, 0, sizeof(p));
      p.vs = vs;
      p.gs = gs;
      p.sample_mask = 0xFFFFFFFFu;
      p.topo = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
      p.dsv = DXGI_FORMAT_UNKNOWN;
      p.node_mask = 0;
      d12p_gfx_pso_line(D12P_GFX_TAG, idx, "gfx_reject", "geometry", dev, rs, &p, 0, 1, why, sizeof(why));
      rs->lpVtbl->Release(rs);
      rs = NULL;
   }

   /* 2. 读 SV_RenderTargetArrayIndex 的像素着色器。空根签名，三角拓扑，一个渲染目标。
    * 本驱动在翻译前按输入签名元数据里的系统值名拒绝，回 E_NOTIMPL。返回码按期望表比对。 */
   dev = d12p_gfx_reject_device(idx, "gfx_reject", "gfx_reject/geometry", "rta_array_index", why, sizeof(why));
   d12p_pso_fill_empty(&ver);
   if (dev != NULL && d12p_gfx_rs_line(D12P_GFX_TAG, idx, "gfx_reject", "rta_array_index", dev, &ver, &rs, why, sizeof(why))) {
      memset(&p, 0, sizeof(p));
      p.vs = vs;
      p.ps = ps_rta;
      p.sample_mask = 0xFFFFFFFFu;
      p.topo = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
      p.nrt = 1;
      p.rtv = rtv;
      p.dsv = DXGI_FORMAT_UNKNOWN;
      p.node_mask = 0;
      d12p_gfx_pso_line(D12P_GFX_TAG, idx, "gfx_reject", "rta_array_index", dev, rs, &p, 0, 1, why, sizeof(why));
      rs->lpVtbl->Release(rs);
      rs = NULL;
   }

   /* 3. 不受支持的渲染目标格式。空根签名，三角拓扑。 */
   dev = d12p_gfx_reject_device(idx, "gfx_reject", "gfx_reject/rta_array_index", "rt_format", why, sizeof(why));
   d12p_pso_fill_empty(&ver);
   if (dev != NULL && d12p_gfx_rs_line(D12P_GFX_TAG, idx, "gfx_reject", "rt_format", dev, &ver, &rs, why, sizeof(why))) {
      memset(&p, 0, sizeof(p));
      p.vs = vs;
      p.ps = ps_color;
      p.sample_mask = 0xFFFFFFFFu;
      p.topo = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
      p.nrt = 1;
      p.rtv = rtv_bad;
      p.dsv = DXGI_FORMAT_UNKNOWN;
      p.node_mask = 0;
      d12p_gfx_pso_line(D12P_GFX_TAG, idx, "gfx_reject", "rt_format", dev, rs, &p, 0, 1, why, sizeof(why));
      rs->lpVtbl->Release(rs);
   }

   d12p_test("gfx_reject", why[0] == '\0', why);
}

/* gfx_loop 取读数的次数：第 1、10、50、100 次之后，此后每 200 次一份；循环次数不在表里时，
 * 最后一次之后另取一份。第 10 次之后的一份是判定的基准。 */
static const unsigned d12p_gfx_marks[] = { 1, 10, 50, 100, 200, 400, 600, 800, 1000 };
#define D12P_GFX_MARK_N (sizeof(d12p_gfx_marks) / sizeof(d12p_gfx_marks[0]))
#define D12P_GFX_READ_MAX (D12P_GFX_MARK_N + 2) /* 另有循环前与预热之后两份 */
#define D12P_GFX_BASE_AT 10u

/* gfx_loop 的一份读数 */
typedef struct D12P_GFX_READING {
   char name[8];            /* 标名：pre（循环前）、0（预热之后）或第几次之后 */
   unsigned handles;        /* GetProcessHandleCount 的值 */
   unsigned long long priv; /* 私有字节数 */
   unsigned long long ms;   /* 自进程创建起的毫秒数 */
   D12P_HTYPES types;       /* 按类型的句柄计数与线程句柄 */
   D12P_THREADS threads;    /* 本进程的线程 ID 表 */
   char new_threads[480];   /* 与上一份相比新出现的线程，写法见 d12p_new_threads */
} D12P_GFX_READING;

/* 取一份读数；prev 是上一份，第一份为 NULL。次序：线程表、句柄统计、新线程的起始地址、句柄数
 * 与私有字节数、时刻。前三步不留下句柄（查起始地址时开的只查询句柄当即关闭），句柄数取在其后，
 * 与下一次建拆之间没有别的调用。 */
static void
d12p_gfx_read(D12P_GFX_READING *r, const D12P_GFX_READING *prev)
{
   d12p_threads(&r->threads);
   d12p_handle_types(&r->types);
   if (prev != NULL)
      d12p_new_threads(&prev->threads, &prev->types, &r->threads, &r->types, r->new_threads, sizeof(r->new_threads));
   else
      snprintf(r->new_threads, sizeof(r->new_threads), "none");
   d12p_proc_usage(&r->handles, &r->priv);
   r->ms = d12p_proc_ms();
}

/* gfx_vs_ps 的一份建拆 d12p_gfx_loop_n 次（缺省 200，-gfxloop 改）。
 * 读数：循环前（pre）、预热一份之后（第 0 次）与 d12p_gfx_marks 中不超过循环次数的各次之后
 * 各取一份。读数写成三行：各份的句柄数、类型统计找到的句柄数、线程数、私有字节数与时刻；相邻
 * 读数之间的类型差；相邻读数之间新出现的线程与其起始地址所在的模块。其后一行结果行。
 * 判定以第 10 次之后为基准：此后的各段读数里，句柄数超过自基准起的最大值（创新高）的段至多
 * 一段为通过，两段及以上记失败。依据：开发板上 x64 探针每个进程恰好多出一次 6 个句柄（线程与
 * 事件），出现在第一次建设备之后约 19～35 秒，落在哪一段读数之间、哪一个适配器上不定，与本循环
 * 的建拆次数无关；泄漏随建拆次数增加，在其后的每一段里都创新高。前 10 次内的增长只打印（运行时
 * 在头几次建管线状态时才起的线程、事件等）。私有字节数只打印（第一次建管线状态时的缓存会让它
 * 在数百 KB 内抖动）。 */
static void
d12p_gfx_loop(unsigned idx, ID3D12Device *dev)
{
   /* 十一份读数约 50 KB，放静态区，不占栈 */
   static D12P_GFX_READING rd[D12P_GFX_READ_MAX];
   unsigned at[D12P_GFX_MARK_N]; /* 循环里取读数的次数，按先后 */
   unsigned nat = 0;
   unsigned nread;
   unsigned base; /* 判定基准在 rd[] 中的下标 */
   unsigned high;
   unsigned grew_n = 0;
   size_t grew_used = 0;
   char grew[160] = "";
   const struct d12p_pso_dxil *vs = d12p_gfx_find("gfx_internal_vs");
   const struct d12p_pso_dxil *ps = d12p_gfx_find("gfx_color_ps");
   static const DXGI_FORMAT rtv[1] = { DXGI_FORMAT_R8G8B8A8_UNORM };
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12RootSignature *rs = NULL;
   D12P_GFX_DESC p;
   unsigned ok = 0;
   unsigned first = 0;
   unsigned long fail_hr = 0;
   int have_fail = 0;
   unsigned next = 0; /* at[] 中下一个要取读数的下标 */
   char why[192] = "";

   for (unsigned i = 0; i < D12P_GFX_MARK_N && d12p_gfx_marks[i] <= d12p_gfx_loop_n; i++)
      at[nat++] = d12p_gfx_marks[i];
   if (nat == 0 || at[nat - 1] != d12p_gfx_loop_n)
      at[nat++] = d12p_gfx_loop_n;
   nread = nat + 2;
   /* 次数不到 10 时没有第 10 次之后的读数，基准取最后一份（没有可比的段） */
   base = nread - 1;
   for (unsigned i = 0; i < nat; i++)
      if (at[i] == D12P_GFX_BASE_AT)
         base = i + 2;
   snprintf(rd[0].name, sizeof(rd[0].name), "pre");
   snprintf(rd[1].name, sizeof(rd[1].name), "0");
   for (unsigned i = 0; i < nat; i++)
      snprintf(rd[i + 2].name, sizeof(rd[i + 2].name), "%u", at[i]);

   if (!d12p_pso_container_ok(vs) || !d12p_pso_container_ok(ps)) {
      printf("D12P-GFX a%u test=gfx_loop stage=container hr=0x%08lx\n", idx, (unsigned long)E_FAIL);
      d12p_test("gfx_loop", 0, "container is not DXBC");
      return;
   }
   d12p_pso_fill_empty(&ver);
   if (!d12p_gfx_rs_line(D12P_GFX_TAG, idx, "gfx_loop", NULL, dev, &ver, &rs, why, sizeof(why))) {
      printf("D12P-GFX a%u test=gfx_loop n=%u ok=0 %s\n", idx, d12p_gfx_loop_n, why);
      d12p_test("gfx_loop", 0, why);
      return;
   }
   memset(&p, 0, sizeof(p));
   p.vs = vs;
   p.ps = ps;
   p.sample_mask = 0xFFFFFFFFu;
   p.topo = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
   p.nrt = 1;
   p.rtv = rtv;
   p.dsv = DXGI_FORMAT_UNKNOWN;
   p.node_mask = 0;

   d12p_gfx_read(&rd[0], NULL);
   /* 预热一份（第 0 次）：成败都继续，循环里的失败另行记 first_fail */
   {
      ID3D12PipelineState *warm = NULL;

      (void)d12p_gfx_create(dev, rs, &p, &warm);
      if (warm != NULL)
         warm->lpVtbl->Release(warm);
   }
   d12p_gfx_read(&rd[1], &rd[0]);
   for (unsigned n = 1; n <= d12p_gfx_loop_n; n++) {
      ID3D12PipelineState *pso = NULL;
      const HRESULT hr = d12p_gfx_create(dev, rs, &p, &pso);
      if (pso != NULL)
         pso->lpVtbl->Release(pso);
      if (SUCCEEDED(hr) && pso != NULL) {
         ok++;
      } else if (!have_fail) {
         have_fail = 1;
         first = n;
         fail_hr = (unsigned long)(SUCCEEDED(hr) ? E_FAIL : hr);
      }
      if (next < nat && n == at[next]) {
         d12p_gfx_read(&rd[next + 2], &rd[next + 1]);
         next++;
      }
   }
   rs->lpVtbl->Release(rs);

   printf("D12P-GFX a%u test=gfx_loop readings at=", idx);
   for (unsigned i = 0; i < nread; i++)
      printf("%s%s", i ? "," : "", rd[i].name);
   printf(" handles=");
   for (unsigned i = 0; i < nread; i++)
      printf("%s%u", i ? "," : "", rd[i].handles);
   printf(" typed=");
   for (unsigned i = 0; i < nread; i++)
      printf("%s%u", i ? "," : "", rd[i].types.typed);
   printf(" threads=");
   for (unsigned i = 0; i < nread; i++)
      printf("%s%u", i ? "," : "", rd[i].threads.total);
   printf(" private_bytes=");
   for (unsigned i = 0; i < nread; i++)
      printf("%s%llu", i ? "," : "", rd[i].priv);
   printf(" ms=");
   for (unsigned i = 0; i < nread; i++)
      printf("%s%llu", i ? "," : "", rd[i].ms);
   printf("\n");

   printf("D12P-GFX a%u test=gfx_loop type_diff", idx);
   for (unsigned i = 1; i < nread; i++) {
      char d[160];
      d12p_htypes_diff(&rd[i - 1].types, &rd[i].types, d, sizeof(d));
      printf(" %s->%s=%s", rd[i - 1].name, rd[i].name, d);
   }
   printf("\n");

   printf("D12P-GFX a%u test=gfx_loop new_threads", idx);
   for (unsigned i = 1; i < nread; i++)
      printf(" %s->%s=%s", rd[i - 1].name, rd[i].name, rd[i].new_threads);
   printf("\n");

   /* 基准之后创新高的段：写成 "<前>-><后>:+<超出此前最大值的个数>" */
   high = rd[base].handles;
   for (unsigned i = base + 1; i < nread; i++) {
      if (rd[i].handles <= high)
         continue;
      if (grew_used < sizeof(grew))
         grew_used += (size_t)snprintf(grew + grew_used, sizeof(grew) - grew_used, "%s%s->%s:+%u",
                                       grew_used ? "," : "", rd[i - 1].name, rd[i].name, rd[i].handles - high);
      grew_n++;
      high = rd[i].handles;
   }
   if (grew[0] == '\0')
      snprintf(grew, sizeof(grew), "none");

   printf("D12P-GFX a%u test=gfx_loop n=%u ok=%u ", idx, d12p_gfx_loop_n, ok);
   if (have_fail)
      printf("first_fail=%u:0x%08lx ", first, fail_hr);
   printf("base=%s handles=%u->%u warmup_handles=%u->%u grew=%s private_bytes=%llu->%llu\n", rd[base].name,
          rd[base].handles, rd[nread - 1].handles, rd[0].handles, rd[base].handles, grew, rd[base].priv,
          rd[nread - 1].priv);

   if (have_fail)
      snprintf(why, sizeof(why), "first_fail=%u:0x%08lx", first, fail_hr);
   else if (grew_n >= 2)
      snprintf(why, sizeof(why), "handles grew in %u segments after n=%s %s", grew_n, rd[base].name, grew);
   d12p_test("gfx_loop", why[0] == '\0', why);
}

/* ---- 图形组共用的运行器 ----------------------------------------------------
 * -gfx、-draw 与 -gsh 共用这个运行器，与其它组的运行器有两处不同：设备建在 11_0 上（图形
 * 对象只能在 11_0 及以上的设备上建），且适配器最高只到核心级时整组 SKIP 并写
 * reason=core_level（给了 -core 时同样）。SKIP 行取所运行分组自己的子测试名；分组的 gate
 * 在核心级判断之后调用（-gsh 用它查 UMA）。
 * 换设备的规则与 d12p_run_group 相同：每个子测试开始前查 GetDeviceRemovedReason，设备
 * 被移除时写一行原因、释放旧设备、按同一个适配器重建 11_0 设备并重查能力；换不出设备时
 * 这个子测试记失败。返回 1 = 至少一个适配器上运行了子测试。
 * require_result 非 0 时（入口 d12p_gfx_run_group_checked）运行器在每个子测试返回后核对
 * 一次：g_test_reported 仍是 0，说明子测试既没有打 TEST 行、也没有经 d12p_test_skip 打
 * SKIP 行，运行器打一行 TEST <名字> FAIL reason=no_result 并计入 fail。没有测到不能当作通过：建对象
 * 失败的分支没走到判定、提前返回的路径、以后新增的测试，都不让这一项无声消失。
 * 用这个入口的组，SKIP 行都要经 d12p_test_skip 打，否则会被当成没有结果。 */
static int
d12p_gfx_run_group_ex(PfnD3D12CreateDevice create12, const D12P_GROUP *group, int require_result)
{
   int ran = 0;

   for (unsigned i = 0; i < g_nad; i++) {
      const unsigned idx = i + 1u;
      D12P_DLLNOTES notes;
      D12P_CTX ctx;
      ID3D12Device *dev = NULL;
      char lb[1024], ub[1024];
      unsigned long long us = 0;
      const char *prev = "create";
      HRESULT hr;

      /* 目标与其它组相同：硬件适配器；给 -warp 时只有 WARP 适配器。适配器入表时的软件
       * 适配器过滤按各组自己的开关判断，公共的枚举代码不为 -gfx 改动，因此在这里跳过。 */
      if (!g_warp && g_ad[i].software)
         continue;
      hr = d12p_create12(create12, (IUnknown *)g_ad[i].dxgi, D3D_FEATURE_LEVEL_11_0, &notes, &dev, &us);

      printf("D12P-CREATE a%u via=dxgi fl=11_0 hr=0x%08lx loaded=%s unloaded=%s us=%llu\n", idx, (unsigned long)hr,
             d12p_notes_list(&notes, D12P_LDR_LOADED, lb, sizeof(lb)),
             d12p_notes_list(&notes, D12P_LDR_UNLOADED, ub, sizeof(ub)), us);
      memset(&ctx, 0, sizeof(ctx));
      ctx.dxgi = g_ad[i].dxgi;

      if (dev == NULL) {
         /* 11_0 设备建不成：另建一台 1_0_CORE 设备查适配器的最高等级，区分核心级与别的原因。
          * 核心级的适配器上运行时在调用驱动之前拒绝 11_0 设备，这里的 hr 不反映驱动。 */
         D12P_DLLNOTES core_notes;
         D12P_DEVCAPS core_caps;
         ID3D12Device *core_dev = NULL;
         int core_level;

         memset(&core_caps, 0, sizeof(core_caps));
         (void)d12p_create12(create12, (IUnknown *)g_ad[i].dxgi, D3D_FEATURE_LEVEL_1_0_CORE, &core_notes,
                             &core_dev, NULL);
         if (core_dev != NULL) {
            d12p_devcaps(core_dev, &core_caps);
            core_dev->lpVtbl->Release(core_dev);
         }
         core_level = d12p_caps_core_only(&core_caps);
         d12p_gfx_skip_all(idx, (unsigned long)hr, core_level ? "reason=core_level" : NULL, group);
         continue;
      }

      d12p_devcaps(dev, &ctx.caps);
      printf("D12P-GFX a%u test=feature_levels hr=0x%08lx max=0x%x\n", idx, (unsigned long)ctx.caps.fl_hr,
             ctx.caps.max_fl);
      d12p_caps_line(idx, &ctx.caps);
      /* 图形管线状态只能在 11_0 及以上的设备上建。适配器最高只到核心级、或给了 -core 时，
       * 整组打 SKIP 并写原因，不建任何图形对象。 */
      if (d12p_caps_core_only(&ctx.caps)) {
         d12p_gfx_skip_all(idx, (unsigned long)hr, "reason=core_level", group);
         dev->lpVtbl->Release(dev);
         continue;
      }
      if (group->gate != NULL && !group->gate(idx, dev, &ctx)) {
         dev->lpVtbl->Release(dev);
         continue;
      }
      ran = 1;
      for (unsigned t = 0; t < group->n; t++) {
         const D12P_SUBTEST *st = &group->tests[t];

         if (!d12p_gfx_ensure_device(create12, idx, &ctx, &dev, prev, st->name))
            continue;
         d12p_gfx_runner.create12 = create12;
         d12p_gfx_runner.ctx = &ctx;
         d12p_gfx_runner.dev = &dev;
         g_test_reported = 0;
         if (st->run_ctx != NULL)
            st->run_ctx(idx, dev, &ctx);
         else
            st->run(idx, dev);
         /* 子测试返回时没有打过判定行（见函数说明） */
         if (require_result && !g_test_reported)
            d12p_test(st->name, 0, "reason=no_result");
         memset(&d12p_gfx_runner, 0, sizeof(d12p_gfx_runner));
         prev = st->name;
      }
      if (dev != NULL) {
         const HRESULT removed = dev->lpVtbl->GetDeviceRemovedReason(dev);

         if (removed != S_OK)
            printf("D12P-DEV a%u device removed by %s reason=0x%08lx\n", idx, prev, (unsigned long)removed);
         dev->lpVtbl->Release(dev);
      }
   }
   return ran;
}

/* 图形组共用的运行器，不核对子测试有没有给出结果：各组自己的 SKIP 行不一定经
 * d12p_test_skip 打，核对会把跳过当成没有结果。 */
static int
d12p_gfx_run_group(PfnD3D12CreateDevice create12, const D12P_GROUP *group)
{
   return d12p_gfx_run_group_ex(create12, group, 0);
}

/* 图形组共用的运行器，另外核对每个子测试都给出了结果：没有判定行的记
 * FAIL reason=no_result（见 d12p_gfx_run_group_ex 的说明）。 */
static int
d12p_gfx_run_group_checked(PfnD3D12CreateDevice create12, const D12P_GROUP *group)
{
   return d12p_gfx_run_group_ex(create12, group, 1);
}

/* -gfx 的子测试，按运行次序 */
static const D12P_SUBTEST d12p_gfx_tests[] = {
   { "gfx_internal", d12p_gfx_internal, NULL },
   { "gfx_vs_ps", d12p_gfx_vs_ps, NULL },
   { "gfx_input", d12p_gfx_input, NULL },
   { "gfx_states", d12p_gfx_states, NULL },
   { "gfx_reject", d12p_gfx_reject, NULL },
   { "gfx_loop", d12p_gfx_loop, NULL },
};
static const D12P_GROUP d12p_gfx_group = {
   d12p_gfx_tests, (unsigned)(sizeof(d12p_gfx_tests) / sizeof(d12p_gfx_tests[0])), NULL,
};

#endif
