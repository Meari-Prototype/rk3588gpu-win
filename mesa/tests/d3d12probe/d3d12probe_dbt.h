/*
 * d3d12probe 的 -dbt 组：在 64×16 的离屏颜色与深度目标上核对深度范围测试。
 * 本文件由 d3d12probe.c 在 d3d12probe_draw.h 之后包含一次，复用它的直接命令三件套，
 * 以及公共的纹理、缓冲、根签名、执行等待与判定工具。所有绘制只落在离屏纹理上。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-TEST-PGFX
 */
#ifndef D12PROBE_DBT_H
#define D12PROBE_DBT_H

#include "d3d12probe_dbt_dxil.h"

#define D12P_DBT_TAG "D12P-DBT"
#define D12P_DBT_W 64u
#define D12P_DBT_H 16u
#define D12P_DBT_PIXELS (D12P_DBT_W * D12P_DBT_H)

static int g_dbt;

typedef struct D12P_DBT_IMAGE {
   unsigned char rgba[D12P_DBT_PIXELS][4];
} D12P_DBT_IMAGE;

typedef struct D12P_DBT_TARGET {
   ID3D12Resource *tex;
   ID3D12Resource *resolve;
   ID3D12Resource *rb;
   ID3D12DescriptorHeap *heap;
   D3D12_CPU_DESCRIPTOR_HANDLE rtv;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp;
   UINT rows;
   UINT64 total;
   UINT samples;
} D12P_DBT_TARGET;

typedef struct D12P_DBT_DEPTH {
   ID3D12Resource *tex;
   ID3D12Resource *rb;
   ID3D12DescriptorHeap *heap;
   D3D12_CPU_DESCRIPTOR_HANDLE dsv;
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp;
   UINT rows;
   UINT64 total;
} D12P_DBT_DEPTH;

static const struct d12p_pso_dxil *
d12p_dbt_find(const char *name)
{
   for (unsigned i = 0; i < d12p_dbt_dxil_count; i++)
      if (strcmp(d12p_dbt_dxil_table[i].name, name) == 0)
         return &d12p_dbt_dxil_table[i];
   return NULL;
}

static void
d12p_dbt_target_destroy(D12P_DBT_TARGET *t)
{
   if (t->rb != NULL)      t->rb->lpVtbl->Release(t->rb);
   if (t->heap != NULL)    t->heap->lpVtbl->Release(t->heap);
   if (t->resolve != NULL) t->resolve->lpVtbl->Release(t->resolve);
   if (t->tex != NULL)     t->tex->lpVtbl->Release(t->tex);
   memset(t, 0, sizeof(*t));
}

static HRESULT
d12p_dbt_target_create(ID3D12Device *dev, UINT samples, D12P_DBT_TARGET *t, const char **stage)
{
   D3D12_RESOURCE_DESC desc, read_desc;
   UINT inc;
   HRESULT hr;

   memset(t, 0, sizeof(*t));
   t->samples = samples;
   d12p_tex_texture_desc(&desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, D12P_DBT_W, D12P_DBT_H, 1, 1,
                         DXGI_FORMAT_R8G8B8A8_UNORM, samples, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
   *stage = "color_texture";
   hr = d12p_tex_committed(dev, &desc, &t->tex);
   if (FAILED(hr) || t->tex == NULL)
      return FAILED(hr) ? hr : E_FAIL;

   read_desc = desc;
   if (samples > 1) {
      *stage = "resolve_texture";
      d12p_tex_texture_desc(&read_desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, D12P_DBT_W, D12P_DBT_H, 1, 1,
                            DXGI_FORMAT_R8G8B8A8_UNORM, 1, D3D12_RESOURCE_FLAG_NONE);
      hr = d12p_tex_committed(dev, &read_desc, &t->resolve);
      if (FAILED(hr) || t->resolve == NULL)
         return FAILED(hr) ? hr : E_FAIL;
   }

   *stage = "color_footprint";
   dev->lpVtbl->GetCopyableFootprints(dev, &read_desc, 0, 1, 0, &t->fp, &t->rows, NULL, &t->total);
   if (t->total == 0 || t->rows != D12P_DBT_H)
      return E_FAIL;
   *stage = "color_readback";
   hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, t->total, D3D12_RESOURCE_FLAG_NONE, &t->rb);
   if (FAILED(hr) || t->rb == NULL)
      return FAILED(hr) ? hr : E_FAIL;

   *stage = "rtv_heap";
   hr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, &t->heap);
   if (FAILED(hr) || t->heap == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   inc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
   t->rtv = d12p_tex_desc_slot(t->heap, 0, inc);
   dev->lpVtbl->CreateRenderTargetView(dev, t->tex, NULL, t->rtv);
   *stage = "ok";
   return S_OK;
}

static void
d12p_dbt_depth_destroy(D12P_DBT_DEPTH *d)
{
   if (d->rb != NULL)   d->rb->lpVtbl->Release(d->rb);
   if (d->heap != NULL) d->heap->lpVtbl->Release(d->heap);
   if (d->tex != NULL)  d->tex->lpVtbl->Release(d->tex);
   memset(d, 0, sizeof(*d));
}

static HRESULT
d12p_dbt_depth_create(ID3D12Device *dev, UINT samples, int readback, D12P_DBT_DEPTH *d, const char **stage)
{
   D3D12_RESOURCE_DESC desc;
   UINT inc;
   HRESULT hr;

   memset(d, 0, sizeof(*d));
   d12p_tex_texture_desc(&desc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, D12P_DBT_W, D12P_DBT_H, 1, 1,
                         DXGI_FORMAT_D32_FLOAT, samples, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL);
   *stage = "depth_texture";
   hr = d12p_tex_committed(dev, &desc, &d->tex);
   if (FAILED(hr) || d->tex == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   *stage = "dsv_heap";
   hr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, &d->heap);
   if (FAILED(hr) || d->heap == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   inc = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev, D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
   d->dsv = d12p_tex_desc_slot(d->heap, 0, inc);
   dev->lpVtbl->CreateDepthStencilView(dev, d->tex, NULL, d->dsv);

   if (readback) {
      *stage = "depth_footprint";
      dev->lpVtbl->GetCopyableFootprints(dev, &desc, 0, 1, 0, &d->fp, &d->rows, NULL, &d->total);
      if (d->total == 0 || d->rows != D12P_DBT_H)
         return E_FAIL;
      *stage = "depth_readback";
      hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, d->total, D3D12_RESOURCE_FLAG_NONE, &d->rb);
      if (FAILED(hr) || d->rb == NULL)
         return FAILED(hr) ? hr : E_FAIL;
   }
   *stage = "ok";
   return S_OK;
}

/* 管线状态流的子对象按 8 字节对齐，与 SDK 的 CD3DX12_PIPELINE_STATE_STREAM_SUBOBJECT 相同。 */
typedef struct __declspec(align(8)) D12P_DBT_SUB_RS {
   D3D12_PIPELINE_STATE_SUBOBJECT_TYPE type;
   ID3D12RootSignature *rs;
} D12P_DBT_SUB_RS;
typedef struct __declspec(align(8)) D12P_DBT_SUB_SHADER {
   D3D12_PIPELINE_STATE_SUBOBJECT_TYPE type;
   D3D12_SHADER_BYTECODE code;
} D12P_DBT_SUB_SHADER;
typedef struct __declspec(align(8)) D12P_DBT_SUB_BLEND {
   D3D12_PIPELINE_STATE_SUBOBJECT_TYPE type;
   D3D12_BLEND_DESC state;
} D12P_DBT_SUB_BLEND;
typedef struct __declspec(align(8)) D12P_DBT_SUB_RAST {
   D3D12_PIPELINE_STATE_SUBOBJECT_TYPE type;
   D3D12_RASTERIZER_DESC state;
} D12P_DBT_SUB_RAST;
typedef struct __declspec(align(8)) D12P_DBT_SUB_DEPTH1 {
   D3D12_PIPELINE_STATE_SUBOBJECT_TYPE type;
   D3D12_DEPTH_STENCIL_DESC1 state;
} D12P_DBT_SUB_DEPTH1;
typedef struct __declspec(align(8)) D12P_DBT_SUB_RTV {
   D3D12_PIPELINE_STATE_SUBOBJECT_TYPE type;
   struct D3D12_RT_FORMAT_ARRAY formats;
} D12P_DBT_SUB_RTV;
typedef struct __declspec(align(8)) D12P_DBT_SUB_FORMAT {
   D3D12_PIPELINE_STATE_SUBOBJECT_TYPE type;
   DXGI_FORMAT format;
} D12P_DBT_SUB_FORMAT;
typedef struct __declspec(align(8)) D12P_DBT_SUB_SAMPLE {
   D3D12_PIPELINE_STATE_SUBOBJECT_TYPE type;
   DXGI_SAMPLE_DESC sample;
} D12P_DBT_SUB_SAMPLE;
typedef struct __declspec(align(8)) D12P_DBT_SUB_UINT {
   D3D12_PIPELINE_STATE_SUBOBJECT_TYPE type;
   UINT value;
} D12P_DBT_SUB_UINT;
typedef struct __declspec(align(8)) D12P_DBT_SUB_TOPO {
   D3D12_PIPELINE_STATE_SUBOBJECT_TYPE type;
   D3D12_PRIMITIVE_TOPOLOGY_TYPE topo;
} D12P_DBT_SUB_TOPO;

typedef struct D12P_DBT_PSO_STREAM {
   D12P_DBT_SUB_RS rs;
   D12P_DBT_SUB_SHADER vs;
   D12P_DBT_SUB_SHADER ps;
   D12P_DBT_SUB_BLEND blend;
   D12P_DBT_SUB_RAST rast;
   D12P_DBT_SUB_DEPTH1 depth;
   D12P_DBT_SUB_RTV rtv;
   D12P_DBT_SUB_FORMAT dsv;
   D12P_DBT_SUB_SAMPLE sample;
   D12P_DBT_SUB_UINT mask;
   D12P_DBT_SUB_TOPO topo;
} D12P_DBT_PSO_STREAM;

static HRESULT
d12p_dbt_pso(ID3D12Device *dev, ID3D12RootSignature *rs, const struct d12p_pso_dxil *ps,
             UINT samples, int with_rt, int color_write, int depth_enable,
             D3D12_DEPTH_WRITE_MASK depth_write, D3D12_COMPARISON_FUNC depth_func,
             int bounds, DXGI_FORMAT dsv_format, ID3D12PipelineState **pso)
{
   const struct d12p_pso_dxil *vs = d12p_dbt_find("dbt_depth_vs");
   ID3D12Device2 *dev2 = NULL;
   D12P_DBT_PSO_STREAM s;
   D3D12_PIPELINE_STATE_STREAM_DESC desc;
   HRESULT hr;

   *pso = NULL;
   if (!d12p_pso_container_ok(vs) || (ps != NULL && !d12p_pso_container_ok(ps)))
      return E_INVALIDARG;
   hr = dev->lpVtbl->QueryInterface(dev, &IID_ID3D12Device2, (void **)&dev2);
   if (FAILED(hr) || dev2 == NULL)
      return FAILED(hr) ? hr : E_FAIL;

   memset(&s, 0, sizeof(s));
   s.rs.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_ROOT_SIGNATURE;
   s.rs.rs = rs;
   s.vs.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_VS;
   s.vs.code.pShaderBytecode = vs->bytes;
   s.vs.code.BytecodeLength = vs->size;
   s.ps.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS;
   if (ps != NULL) {
      s.ps.code.pShaderBytecode = ps->bytes;
      s.ps.code.BytecodeLength = ps->size;
   }
   s.blend.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_BLEND;
   d12p_gfx_default_blend(&s.blend.state);
   s.blend.state.RenderTarget[0].RenderTargetWriteMask =
      color_write ? D3D12_COLOR_WRITE_ENABLE_ALL : 0;
   s.rast.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RASTERIZER;
   d12p_gfx_default_rasterizer(&s.rast.state);
   s.rast.state.CullMode = D3D12_CULL_MODE_NONE;
   s.depth.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL1;
   d12p_gfx_default_depth_stencil((D3D12_DEPTH_STENCIL_DESC *)&s.depth.state);
   s.depth.state.DepthEnable = depth_enable;
   s.depth.state.DepthWriteMask = depth_write;
   s.depth.state.DepthFunc = depth_func;
   s.depth.state.StencilEnable = FALSE;
   s.depth.state.DepthBoundsTestEnable = bounds;
   s.rtv.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RENDER_TARGET_FORMATS;
   s.rtv.formats.NumRenderTargets = with_rt ? 1u : 0u;
   if (with_rt)
      s.rtv.formats.RTFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
   s.dsv.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL_FORMAT;
   s.dsv.format = dsv_format;
   s.sample.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_DESC;
   s.sample.sample.Count = samples;
   s.sample.sample.Quality = 0;
   s.mask.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_MASK;
   s.mask.value = 0xffffffffu;
   s.topo.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PRIMITIVE_TOPOLOGY;
   s.topo.topo = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;

   memset(&desc, 0, sizeof(desc));
   desc.SizeInBytes = sizeof(s);
   desc.pPipelineStateSubobjectStream = &s;
   hr = dev2->lpVtbl->CreatePipelineState(dev2, &desc, &IID_ID3D12PipelineState, (void **)pso);
   dev2->lpVtbl->Release(dev2);
   return hr;
}

static HRESULT
d12p_dbt_root(ID3D12Device *dev, int early_uav, ID3D12RootSignature **rs)
{
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   D3D12_ROOT_PARAMETER1 param;
   const char *stage = "serialize";

   d12p_pso_fill_empty(&ver);
   if (early_uav) {
      memset(&param, 0, sizeof(param));
      param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
      param.Descriptor.ShaderRegister = 0;
      param.Descriptor.RegisterSpace = 0;
      param.Descriptor.Flags = D3D12_ROOT_DESCRIPTOR_FLAG_NONE;
      param.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
      ver.Desc_1_2.NumParameters = 1;
      ver.Desc_1_2.pParameters = &param;
   }
   return d12p_pso_open_rs(dev, &ver, rs, &stage);
}

typedef struct D12P_DBT_OBJ {
   D12P_DRAW_PASS pass;
   ID3D12GraphicsCommandList1 *list1;
   ID3D12RootSignature *rs;
   ID3D12PipelineState *prep;
   ID3D12PipelineState *color;
   D12P_DBT_TARGET target[3];
   D12P_DBT_DEPTH depth;
   unsigned ntarget;
} D12P_DBT_OBJ;

static void
d12p_dbt_obj_destroy(D12P_DBT_OBJ *o)
{
   for (unsigned i = 0; i < 3; i++)
      d12p_dbt_target_destroy(&o->target[i]);
   d12p_dbt_depth_destroy(&o->depth);
   if (o->color != NULL) o->color->lpVtbl->Release(o->color);
   if (o->prep != NULL)  o->prep->lpVtbl->Release(o->prep);
   if (o->rs != NULL)    o->rs->lpVtbl->Release(o->rs);
   if (o->list1 != NULL) o->list1->lpVtbl->Release(o->list1);
   d12p_draw_pass_destroy(&o->pass);
   memset(o, 0, sizeof(*o));
}

static HRESULT
d12p_dbt_obj_create(ID3D12Device *dev, UINT samples, unsigned ntarget, D12P_DBT_OBJ *o, const char **stage)
{
   HRESULT hr;

   memset(o, 0, sizeof(*o));
   o->ntarget = ntarget;
   *stage = "root_signature";
   hr = d12p_dbt_root(dev, 0, &o->rs);
   if (FAILED(hr) || o->rs == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   *stage = "prep_pso";
   hr = d12p_dbt_pso(dev, o->rs, NULL, samples, 1, 0, 1, D3D12_DEPTH_WRITE_MASK_ALL,
                     D3D12_COMPARISON_FUNC_ALWAYS, 0, DXGI_FORMAT_D32_FLOAT, &o->prep);
   if (FAILED(hr) || o->prep == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   *stage = "color_pso";
   hr = d12p_dbt_pso(dev, o->rs, d12p_dbt_find("dbt_color_ps"), samples, 1, 1, 1,
                     D3D12_DEPTH_WRITE_MASK_ZERO, D3D12_COMPARISON_FUNC_ALWAYS, 1,
                     DXGI_FORMAT_D32_FLOAT, &o->color);
   if (FAILED(hr) || o->color == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   *stage = "direct_pass";
   hr = d12p_draw_pass_create(dev, &o->pass);
   if (FAILED(hr) || o->pass.list == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   *stage = "command_list1";
   hr = o->pass.list->lpVtbl->QueryInterface(o->pass.list, &IID_ID3D12GraphicsCommandList1, (void **)&o->list1);
   if (FAILED(hr) || o->list1 == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   for (unsigned i = 0; i < ntarget; i++) {
      hr = d12p_dbt_target_create(dev, samples, &o->target[i], stage);
      if (FAILED(hr))
         return hr;
   }
   hr = d12p_dbt_depth_create(dev, samples, 0, &o->depth, stage);
   return hr;
}

/* 绑渲染目标、视口与裁剪框。视口深度范围固定为 0.25 时，顶点段写出的 z 一律映射到 0.25
 * （dbt_early 需要一条 z=0.25 的矩形，同时不改动公共顶点段）。 */
static void
d12p_dbt_state(ID3D12GraphicsCommandList *cl, const D12P_DBT_TARGET *t, const D12P_DBT_DEPTH *d,
               int fixed_quarter)
{
   D3D12_VIEWPORT vp;
   D3D12_RECT sc;

   cl->lpVtbl->OMSetRenderTargets(cl, t != NULL ? 1u : 0u, t != NULL ? &t->rtv : NULL, FALSE,
                                  d != NULL ? &d->dsv : NULL);
   memset(&vp, 0, sizeof(vp));
   vp.Width = (float)D12P_DBT_W;
   vp.Height = (float)D12P_DBT_H;
   vp.MinDepth = fixed_quarter ? 0.25f : 0.0f;
   vp.MaxDepth = fixed_quarter ? 0.25f : 1.0f;
   sc.left = 0;
   sc.top = 0;
   sc.right = D12P_DBT_W;
   sc.bottom = D12P_DBT_H;
   cl->lpVtbl->RSSetViewports(cl, 1, &vp);
   cl->lpVtbl->RSSetScissorRects(cl, 1, &sc);
}

static void
d12p_dbt_draw(ID3D12GraphicsCommandList *cl, ID3D12RootSignature *rs, ID3D12PipelineState *pso,
              const D12P_DBT_TARGET *t, const D12P_DBT_DEPTH *d, int fixed_quarter)
{
   d12p_dbt_state(cl, t, d, fixed_quarter);
   cl->lpVtbl->SetGraphicsRootSignature(cl, rs);
   cl->lpVtbl->SetPipelineState(cl, pso);
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);
}

/* Bundle 只能记录表里允许的那一部分命令：渲染目标、视口、裁剪框与根签名由执行它的直接
 * 列表给出，Bundle 只设自己的管线状态（Bundle 不继承父列表的管线状态）并绘制。 */
static void
d12p_dbt_bundle_record(ID3D12GraphicsCommandList *cl, ID3D12PipelineState *pso)
{
   cl->lpVtbl->SetPipelineState(cl, pso);
   cl->lpVtbl->IASetPrimitiveTopology(cl, D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   cl->lpVtbl->DrawInstanced(cl, 6, 1, 0, 0);
}

static void
d12p_dbt_clear(ID3D12GraphicsCommandList *cl, const D12P_DBT_TARGET *t, const D12P_DBT_DEPTH *d, float depth)
{
   static const float black[4] = { 0.0f, 0.0f, 0.0f, 1.0f };

   if (t != NULL)
      cl->lpVtbl->ClearRenderTargetView(cl, t->rtv, black, 0, NULL);
   if (d != NULL)
      cl->lpVtbl->ClearDepthStencilView(cl, d->dsv, D3D12_CLEAR_FLAG_DEPTH, depth, 0, 0, NULL);
}

static void
d12p_dbt_copy_texture(ID3D12GraphicsCommandList *cl, ID3D12Resource *dst, ID3D12Resource *src,
                      const D3D12_PLACED_SUBRESOURCE_FOOTPRINT *fp)
{
   D3D12_TEXTURE_COPY_LOCATION d, s;

   memset(&d, 0, sizeof(d));
   d.pResource = dst;
   d.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
   d.PlacedFootprint = *fp;
   memset(&s, 0, sizeof(s));
   s.pResource = src;
   s.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
   s.SubresourceIndex = 0;
   cl->lpVtbl->CopyTextureRegion(cl, &d, 0, 0, 0, &s, NULL);
}

static void
d12p_dbt_color_copy(ID3D12GraphicsCommandList *cl, D12P_DBT_TARGET *t)
{
   ID3D12Resource *src = t->tex;

   if (t->samples > 1) {
      d12p_compute_transition(cl, t->tex, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_RESOLVE_SOURCE);
      d12p_compute_transition(cl, t->resolve, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RESOLVE_DEST);
      cl->lpVtbl->ResolveSubresource(cl, t->resolve, 0, t->tex, 0, DXGI_FORMAT_R8G8B8A8_UNORM);
      d12p_compute_transition(cl, t->resolve, D3D12_RESOURCE_STATE_RESOLVE_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
      src = t->resolve;
   } else {
      d12p_compute_transition(cl, src, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
   }
   d12p_dbt_copy_texture(cl, t->rb, src, &t->fp);
}

static HRESULT
d12p_dbt_read(const D12P_DBT_TARGET *t, D12P_DBT_IMAGE *image)
{
   D3D12_RANGE all;
   void *p = NULL;
   HRESULT hr;

   all.Begin = 0;
   all.End = (SIZE_T)t->total;
   hr = t->rb->lpVtbl->Map(t->rb, 0, &all, &p);
   if (FAILED(hr) || p == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   for (unsigned y = 0; y < D12P_DBT_H; y++) {
      for (unsigned x = 0; x < D12P_DBT_W; x++) {
         const unsigned char *src = (const unsigned char *)p + (SIZE_T)t->fp.Offset +
                                    (SIZE_T)y * t->fp.Footprint.RowPitch + (SIZE_T)x * 4u;
         memcpy(image->rgba[y * D12P_DBT_W + x], src, 4);
      }
   }
   t->rb->lpVtbl->Unmap(t->rb, 0, NULL);
   return S_OK;
}

static int
d12p_dbt_green(const unsigned char *rgba)
{
   return rgba[0] == 0 && rgba[1] == 255 && rgba[2] == 0;
}

static unsigned
d12p_dbt_columns(const D12P_DBT_IMAGE *image, unsigned *partial)
{
   unsigned columns = 0;

   *partial = 0;
   for (unsigned x = 0; x < D12P_DBT_W; x++) {
      unsigned green = 0;
      for (unsigned y = 0; y < D12P_DBT_H; y++)
         green += d12p_dbt_green(image->rgba[y * D12P_DBT_W + x]) ? 1u : 0u;
      if (green == D12P_DBT_H)
         columns++;
      else if (green != 0)
         (*partial)++;
   }
   return columns;
}

static unsigned
d12p_dbt_mismatch(const D12P_DBT_IMAGE *image, unsigned lo, unsigned hi, unsigned *first)
{
   unsigned mismatch = 0;

   *first = D12P_DBT_PIXELS;
   for (unsigned y = 0; y < D12P_DBT_H; y++) {
      for (unsigned x = 0; x < D12P_DBT_W; x++) {
         const unsigned i = y * D12P_DBT_W + x;
         const int want = x >= lo && x <= hi;
         const int got = d12p_dbt_green(image->rgba[i]);
         const int black = image->rgba[i][0] == 0 && image->rgba[i][1] == 0 && image->rgba[i][2] == 0;
         if ((want && !got) || (!want && !black)) {
            if (*first == D12P_DBT_PIXELS)
               *first = i;
            mismatch++;
         }
      }
   }
   return mismatch;
}

static int
d12p_dbt_run_result(HRESULT close_hr, const D12P_CMD_RUN *run, HRESULT removed, char *why, size_t why_sz)
{
   char runwhy[160] = "";

   d12p_cmd_run_why(run, runwhy, sizeof(runwhy));
   if (FAILED(close_hr))
      snprintf(why, why_sz, "object=command_list field=Close value=0x%08lx", (unsigned long)close_hr);
   else if (runwhy[0] != '\0')
      snprintf(why, why_sz, "object=direct_queue %s", runwhy);
   else if (removed != S_OK)
      snprintf(why, why_sz, "object=device field=GetDeviceRemovedReason value=0x%08lx", (unsigned long)removed);
   return why[0] == '\0';
}

static void
d12p_dbt_setup_why(const char *stage, HRESULT hr, char *why, size_t why_sz)
{
   if (why[0] == '\0')
      snprintf(why, why_sz, "stage=%s object=%s field=HRESULT value=0x%08lx", stage, stage, (unsigned long)hr);
}

static void
d12p_dbt_basic(unsigned idx, ID3D12Device *dev, const char *name, float minv, float maxv,
               unsigned lo, unsigned hi)
{
   D12P_DBT_OBJ o;
   D12P_DBT_IMAGE image;
   D12P_CMD_RUN run;
   const char *stage = "setup";
   HRESULT hr = S_OK, close_hr = E_FAIL, read_hr = E_FAIL, removed;
   unsigned columns = 0, partial = 0, mismatch = D12P_DBT_PIXELS, first = D12P_DBT_PIXELS;
   char why[256] = "";
   ID3D12GraphicsCommandList *cl;

   memset(&run, 0, sizeof(run));
   run.wait = WAIT_FAILED;
   hr = d12p_dbt_obj_create(dev, 1, 1, &o, &stage);
   if (SUCCEEDED(hr)) {
      cl = o.pass.list;
      d12p_compute_transition(cl, o.target[0].tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
      d12p_compute_transition(cl, o.depth.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_DEPTH_WRITE);
      d12p_dbt_clear(cl, &o.target[0], &o.depth, 1.0f);
      d12p_dbt_draw(cl, o.rs, o.prep, &o.target[0], &o.depth, 0);
      o.list1->lpVtbl->OMSetDepthBounds(o.list1, minv, maxv);
      d12p_dbt_draw(cl, o.rs, o.color, &o.target[0], &o.depth, 0);
      d12p_dbt_color_copy(cl, &o.target[0]);
      close_hr = cl->lpVtbl->Close(cl);
      d12p_cmd_execute_wait(dev, o.pass.queue, cl, &run);
      if (SUCCEEDED(close_hr) && run.wait == WAIT_OBJECT_0)
         read_hr = d12p_dbt_read(&o.target[0], &image);
      if (SUCCEEDED(read_hr)) {
         columns = d12p_dbt_columns(&image, &partial);
         mismatch = d12p_dbt_mismatch(&image, lo, hi, &first);
      }
   }
   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   printf(D12P_DBT_TAG " a%u test=%s bounds=%.9g,%.9g columns=%u range=%u..%u partial=%u mismatch=%u first=%u "
          "close_hr=0x%08lx wait=%lu read_hr=0x%08lx removed=0x%08lx\n",
          idx, name, minv, maxv, columns, lo, hi, partial, mismatch, first, (unsigned long)close_hr,
          (unsigned long)run.wait, (unsigned long)read_hr, (unsigned long)removed);
   if (FAILED(hr))
      d12p_dbt_setup_why(stage, hr, why, sizeof(why));
   else if (!d12p_dbt_run_result(close_hr, &run, removed, why, sizeof(why)))
      ;
   else if (FAILED(read_hr))
      snprintf(why, sizeof(why), "object=color_readback field=Map value=0x%08lx", (unsigned long)read_hr);
   else if (mismatch != 0 || partial != 0)
      snprintf(why, sizeof(why), "object=color_readback field=pixels mismatch=%u partial=%u first=%u", mismatch,
               partial, first);
   d12p_dbt_obj_destroy(&o);
   d12p_test(name, why[0] == '\0', why);
}

static void d12p_dbt_mid(unsigned i, ID3D12Device *d) { d12p_dbt_basic(i, d, "dbt_mid", 0.25f, 0.75f, 16, 47); }
static void d12p_dbt_full(unsigned i, ID3D12Device *d) { d12p_dbt_basic(i, d, "dbt_full", 0.0f, 1.0f, 0, 63); }
static void d12p_dbt_inverted(unsigned i, ID3D12Device *d) { d12p_dbt_basic(i, d, "dbt_inverted", 0.75f, 0.25f, 1, 0); }
static void d12p_dbt_left(unsigned i, ID3D12Device *d) { d12p_dbt_basic(i, d, "dbt_left", 0.0f, 0.5f, 0, 31); }
static void d12p_dbt_exact(unsigned i, ID3D12Device *d)
{
   d12p_dbt_basic(i, d, "dbt_exact_edge", 16.5f / 64.0f, 47.5f / 64.0f, 16, 47);
}
static void d12p_dbt_nan(unsigned i, ID3D12Device *d)
{
   UINT32 bits = 0x7fc00000u;
   float nan_value;
   memcpy(&nan_value, &bits, sizeof(nan_value));
   d12p_dbt_basic(i, d, "dbt_nan", nan_value, nan_value, 1, 0);
}

static void
d12p_dbt_dynamic(unsigned idx, ID3D12Device *dev)
{
   D12P_DBT_OBJ o;
   D12P_DBT_IMAGE image[2];
   D12P_CMD_RUN run;
   const char *stage = "setup";
   HRESULT hr = S_OK, close_hr = E_FAIL, read_hr = E_FAIL, removed;
   unsigned columns[2] = { 0, 0 }, partial[2] = { 0, 0 }, mismatch[2] = { D12P_DBT_PIXELS, D12P_DBT_PIXELS };
   unsigned first;
   char why[256] = "";
   ID3D12GraphicsCommandList *cl;

   memset(&run, 0, sizeof(run));
   run.wait = WAIT_FAILED;
   hr = d12p_dbt_obj_create(dev, 1, 2, &o, &stage);
   if (SUCCEEDED(hr)) {
      cl = o.pass.list;
      for (unsigned n = 0; n < 2; n++) {
         d12p_compute_transition(cl, o.target[n].tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
         d12p_dbt_clear(cl, &o.target[n], NULL, 0.0f);
      }
      d12p_compute_transition(cl, o.depth.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_DEPTH_WRITE);
      d12p_dbt_clear(cl, NULL, &o.depth, 1.0f);
      d12p_dbt_draw(cl, o.rs, o.prep, &o.target[0], &o.depth, 0);
      o.list1->lpVtbl->OMSetDepthBounds(o.list1, 0.0f, 0.5f);
      d12p_dbt_draw(cl, o.rs, o.color, &o.target[0], &o.depth, 0);
      o.list1->lpVtbl->OMSetDepthBounds(o.list1, 0.25f, 0.75f);
      d12p_dbt_draw(cl, o.rs, o.color, &o.target[1], &o.depth, 0);
      for (unsigned n = 0; n < 2; n++)
         d12p_dbt_color_copy(cl, &o.target[n]);
      close_hr = cl->lpVtbl->Close(cl);
      d12p_cmd_execute_wait(dev, o.pass.queue, cl, &run);
      if (SUCCEEDED(close_hr) && run.wait == WAIT_OBJECT_0) {
         read_hr = d12p_dbt_read(&o.target[0], &image[0]);
         if (SUCCEEDED(read_hr))
            read_hr = d12p_dbt_read(&o.target[1], &image[1]);
      }
      if (SUCCEEDED(read_hr)) {
         columns[0] = d12p_dbt_columns(&image[0], &partial[0]);
         columns[1] = d12p_dbt_columns(&image[1], &partial[1]);
         mismatch[0] = d12p_dbt_mismatch(&image[0], 0, 31, &first);
         mismatch[1] = d12p_dbt_mismatch(&image[1], 16, 47, &first);
      }
   }
   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   printf(D12P_DBT_TAG " a%u test=dbt_dynamic left_columns=%u mid_columns=%u partial=%u,%u mismatch=%u,%u "
          "close_hr=0x%08lx wait=%lu read_hr=0x%08lx removed=0x%08lx\n",
          idx, columns[0], columns[1], partial[0], partial[1], mismatch[0], mismatch[1],
          (unsigned long)close_hr, (unsigned long)run.wait, (unsigned long)read_hr, (unsigned long)removed);
   if (FAILED(hr))
      d12p_dbt_setup_why(stage, hr, why, sizeof(why));
   else if (!d12p_dbt_run_result(close_hr, &run, removed, why, sizeof(why)))
      ;
   else if (FAILED(read_hr) || mismatch[0] || mismatch[1] || partial[0] || partial[1])
      snprintf(why, sizeof(why), "object=two_color_targets read_hr=0x%08lx mismatch=%u,%u partial=%u,%u",
               (unsigned long)read_hr, mismatch[0], mismatch[1], partial[0], partial[1]);
   d12p_dbt_obj_destroy(&o);
   d12p_test("dbt_dynamic", why[0] == '\0', why);
}

static void
d12p_dbt_bundle(unsigned idx, ID3D12Device *dev)
{
   D12P_DBT_OBJ o;
   D12P_DBT_IMAGE image[3];
   D12P_CMD_RUN run;
   ID3D12CommandAllocator *alloc[2] = { NULL, NULL };
   ID3D12GraphicsCommandList *bundle[2] = { NULL, NULL };
   ID3D12GraphicsCommandList1 *bundle1[2] = { NULL, NULL };
   const char *stage = "setup";
   HRESULT hr = S_OK, close_hr = E_FAIL, read_hr = E_FAIL, removed;
   unsigned columns[3] = { 0, 0, 0 }, mismatch[3] = { D12P_DBT_PIXELS, D12P_DBT_PIXELS, D12P_DBT_PIXELS };
   unsigned partial = 0, first;
   char why[256] = "";
   ID3D12GraphicsCommandList *cl;

   memset(&run, 0, sizeof(run));
   run.wait = WAIT_FAILED;
   hr = d12p_dbt_obj_create(dev, 1, 3, &o, &stage);
   for (unsigned n = 0; SUCCEEDED(hr) && n < 2; n++) {
      stage = "bundle_allocator";
      hr = dev->lpVtbl->CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_BUNDLE, &IID_ID3D12CommandAllocator,
                                               (void **)&alloc[n]);
      if (FAILED(hr))
         break;
      stage = "bundle_list";
      hr = dev->lpVtbl->CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_BUNDLE, alloc[n], NULL,
                                          &IID_ID3D12GraphicsCommandList, (void **)&bundle[n]);
      if (FAILED(hr))
         break;
      stage = "bundle_list1";
      hr = bundle[n]->lpVtbl->QueryInterface(bundle[n], &IID_ID3D12GraphicsCommandList1, (void **)&bundle1[n]);
      if (FAILED(hr))
         break;
   }
   if (SUCCEEDED(hr)) {
      d12p_dbt_bundle_record(bundle[0], o.color);
      close_hr = bundle[0]->lpVtbl->Close(bundle[0]);
      if (FAILED(close_hr))
         hr = close_hr;
   }
   if (SUCCEEDED(hr)) {
      bundle1[1]->lpVtbl->OMSetDepthBounds(bundle1[1], 0.0f, 0.5f);
      d12p_dbt_bundle_record(bundle[1], o.color);
      close_hr = bundle[1]->lpVtbl->Close(bundle[1]);
      if (FAILED(close_hr))
         hr = close_hr;
   }
   if (SUCCEEDED(hr)) {
      cl = o.pass.list;
      for (unsigned n = 0; n < 3; n++) {
         d12p_compute_transition(cl, o.target[n].tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
         d12p_dbt_clear(cl, &o.target[n], NULL, 0.0f);
      }
      d12p_compute_transition(cl, o.depth.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_DEPTH_WRITE);
      d12p_dbt_clear(cl, NULL, &o.depth, 1.0f);
      d12p_dbt_draw(cl, o.rs, o.prep, &o.target[0], &o.depth, 0);
      o.list1->lpVtbl->OMSetDepthBounds(o.list1, 0.25f, 0.75f);
      /* 渲染目标、视口与根签名由直接列表给出：Bundle 不能设这几项，执行时从直接列表
       * 继承。Bundle 0 只含绘制，继承直接列表的 (0.25, 0.75)。 */
      cl->lpVtbl->SetGraphicsRootSignature(cl, o.rs);
      d12p_dbt_state(cl, &o.target[0], &o.depth, 0);
      cl->lpVtbl->ExecuteBundle(cl, bundle[0]);
      d12p_dbt_state(cl, &o.target[1], &o.depth, 0);
      cl->lpVtbl->ExecuteBundle(cl, bundle[1]);
      /* Bundle 的界限留在直接列表上；重绑其它图形状态，但不再设界限。 */
      d12p_dbt_draw(cl, o.rs, o.color, &o.target[2], &o.depth, 0);
      for (unsigned n = 0; n < 3; n++)
         d12p_dbt_color_copy(cl, &o.target[n]);
      close_hr = cl->lpVtbl->Close(cl);
      d12p_cmd_execute_wait(dev, o.pass.queue, cl, &run);
      if (SUCCEEDED(close_hr) && run.wait == WAIT_OBJECT_0) {
         for (unsigned n = 0; n < 3; n++) {
            read_hr = d12p_dbt_read(&o.target[n], &image[n]);
            if (FAILED(read_hr))
               break;
         }
      }
      if (SUCCEEDED(read_hr)) {
         const unsigned lo[3] = { 16, 0, 0 };
         const unsigned hi[3] = { 47, 31, 31 };
         for (unsigned n = 0; n < 3; n++) {
            unsigned part = 0;
            columns[n] = d12p_dbt_columns(&image[n], &part);
            partial += part;
            mismatch[n] = d12p_dbt_mismatch(&image[n], lo[n], hi[n], &first);
         }
      }
   }
   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   printf(D12P_DBT_TAG " a%u test=dbt_bundle inherited_columns=%u bundle_columns=%u persisted_columns=%u "
          "partial=%u mismatch=%u,%u,%u close_hr=0x%08lx wait=%lu read_hr=0x%08lx removed=0x%08lx\n",
          idx, columns[0], columns[1], columns[2], partial, mismatch[0], mismatch[1], mismatch[2],
          (unsigned long)close_hr, (unsigned long)run.wait, (unsigned long)read_hr, (unsigned long)removed);
   if (FAILED(hr))
      d12p_dbt_setup_why(stage, hr, why, sizeof(why));
   else if (!d12p_dbt_run_result(close_hr, &run, removed, why, sizeof(why)))
      ;
   else if (FAILED(read_hr) || mismatch[0] || mismatch[1] || mismatch[2] || partial)
      snprintf(why, sizeof(why), "object=bundle_targets read_hr=0x%08lx mismatch=%u,%u,%u partial=%u",
               (unsigned long)read_hr, mismatch[0], mismatch[1], mismatch[2], partial);
   for (unsigned n = 0; n < 2; n++) {
      if (bundle1[n] != NULL) bundle1[n]->lpVtbl->Release(bundle1[n]);
      if (bundle[n] != NULL)  bundle[n]->lpVtbl->Release(bundle[n]);
      if (alloc[n] != NULL)   alloc[n]->lpVtbl->Release(alloc[n]);
   }
   d12p_dbt_obj_destroy(&o);
   d12p_test("dbt_bundle", why[0] == '\0', why);
}

static void
d12p_dbt_msaa4(unsigned idx, ID3D12Device *dev)
{
   D12P_DBT_OBJ o;
   D12P_DBT_IMAGE image;
   D12P_CMD_RUN run;
   const char *stage = "setup";
   HRESULT hr = S_OK, close_hr = E_FAIL, read_hr = E_FAIL, removed;
   unsigned mismatch = D12P_DBT_PIXELS, first = D12P_DBT_PIXELS;
   unsigned g16 = 0, g47 = 0;
   char why[256] = "";
   ID3D12GraphicsCommandList *cl;

   memset(&run, 0, sizeof(run));
   run.wait = WAIT_FAILED;
   hr = d12p_dbt_obj_create(dev, 4, 1, &o, &stage);
   if (SUCCEEDED(hr)) {
      cl = o.pass.list;
      d12p_compute_transition(cl, o.target[0].tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
      d12p_compute_transition(cl, o.depth.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_DEPTH_WRITE);
      d12p_dbt_clear(cl, &o.target[0], &o.depth, 1.0f);
      d12p_dbt_draw(cl, o.rs, o.prep, &o.target[0], &o.depth, 0);
      o.list1->lpVtbl->OMSetDepthBounds(o.list1, 16.5f / 64.0f, 47.5f / 64.0f);
      d12p_dbt_draw(cl, o.rs, o.color, &o.target[0], &o.depth, 0);
      d12p_dbt_color_copy(cl, &o.target[0]);
      close_hr = cl->lpVtbl->Close(cl);
      d12p_cmd_execute_wait(dev, o.pass.queue, cl, &run);
      if (SUCCEEDED(close_hr) && run.wait == WAIT_OBJECT_0)
         read_hr = d12p_dbt_read(&o.target[0], &image);
      if (SUCCEEDED(read_hr)) {
         mismatch = 0;
         g16 = image.rgba[16][1];
         g47 = image.rgba[47][1];
         for (unsigned y = 0; y < D12P_DBT_H; y++) {
            for (unsigned x = 0; x < D12P_DBT_W; x++) {
               const unsigned g = image.rgba[y * D12P_DBT_W + x][1];
               int ok = x == 16 || x == 47 ? (g == 127 || g == 128)
                         : x >= 17 && x <= 46 ? g == 255 : g == 0;
               if (!ok) {
                  if (first == D12P_DBT_PIXELS)
                     first = y * D12P_DBT_W + x;
                  mismatch++;
               }
            }
         }
      }
   }
   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   printf(D12P_DBT_TAG " a%u test=dbt_msaa4 samples=4 bounds=0.2578125,0.7421875 g16=%u g47=%u "
          "inner=17..46 mismatch=%u first=%u close_hr=0x%08lx wait=%lu read_hr=0x%08lx removed=0x%08lx\n",
          idx, g16, g47, mismatch, first, (unsigned long)close_hr, (unsigned long)run.wait,
          (unsigned long)read_hr, (unsigned long)removed);
   if (FAILED(hr))
      d12p_dbt_setup_why(stage, hr, why, sizeof(why));
   else if (!d12p_dbt_run_result(close_hr, &run, removed, why, sizeof(why)))
      ;
   else if (FAILED(read_hr) || mismatch)
      snprintf(why, sizeof(why), "object=msaa_resolve read_hr=0x%08lx mismatch=%u first=%u g16=%u g47=%u",
               (unsigned long)read_hr, mismatch, first, g16, g47);
   d12p_dbt_obj_destroy(&o);
   d12p_test("dbt_msaa4", why[0] == '\0', why);
}

static void
d12p_dbt_occlusion(unsigned idx, ID3D12Device *dev)
{
   D12P_DRAW_PASS pass;
   D12P_DBT_DEPTH depth;
   D12P_CMD_RUN run;
   ID3D12GraphicsCommandList1 *list1 = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *prep = NULL, *test = NULL;
   ID3D12QueryHeap *qheap = NULL;
   ID3D12Resource *qrb = NULL;
   D3D12_QUERY_HEAP_DESC qd;
   const char *stage = "root_signature";
   HRESULT hr = S_OK, close_hr = E_FAIL, read_hr = E_FAIL, removed;
   UINT64 samples = 0xffffffffffffffffull;
   char why[256] = "";
   ID3D12GraphicsCommandList *cl;

   memset(&pass, 0, sizeof(pass));
   memset(&depth, 0, sizeof(depth));
   memset(&run, 0, sizeof(run));
   run.wait = WAIT_FAILED;
   hr = d12p_dbt_root(dev, 0, &rs);
   if (SUCCEEDED(hr)) {
      stage = "prep_pso";
      hr = d12p_dbt_pso(dev, rs, NULL, 1, 0, 0, 1, D3D12_DEPTH_WRITE_MASK_ALL,
                        D3D12_COMPARISON_FUNC_ALWAYS, 0, DXGI_FORMAT_D32_FLOAT, &prep);
   }
   if (SUCCEEDED(hr)) {
      stage = "occlusion_pso";
      hr = d12p_dbt_pso(dev, rs, NULL, 1, 0, 0, 1, D3D12_DEPTH_WRITE_MASK_ZERO,
                        D3D12_COMPARISON_FUNC_ALWAYS, 1, DXGI_FORMAT_D32_FLOAT, &test);
   }
   if (SUCCEEDED(hr))
      hr = d12p_dbt_depth_create(dev, 1, 0, &depth, &stage);
   if (SUCCEEDED(hr)) {
      stage = "direct_pass";
      hr = d12p_draw_pass_create(dev, &pass);
   }
   if (SUCCEEDED(hr)) {
      stage = "command_list1";
      hr = pass.list->lpVtbl->QueryInterface(pass.list, &IID_ID3D12GraphicsCommandList1, (void **)&list1);
   }
   if (SUCCEEDED(hr)) {
      stage = "query_heap";
      memset(&qd, 0, sizeof(qd));
      qd.Type = D3D12_QUERY_HEAP_TYPE_OCCLUSION;
      qd.Count = 1;
      hr = dev->lpVtbl->CreateQueryHeap(dev, &qd, &IID_ID3D12QueryHeap, (void **)&qheap);
   }
   if (SUCCEEDED(hr)) {
      stage = "query_readback";
      hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, 8, D3D12_RESOURCE_FLAG_NONE, &qrb);
   }
   if (SUCCEEDED(hr)) {
      cl = pass.list;
      d12p_compute_transition(cl, depth.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_DEPTH_WRITE);
      d12p_dbt_clear(cl, NULL, &depth, 1.0f);
      d12p_dbt_draw(cl, rs, prep, NULL, &depth, 0);
      list1->lpVtbl->OMSetDepthBounds(list1, 0.25f, 0.75f);
      cl->lpVtbl->BeginQuery(cl, qheap, D3D12_QUERY_TYPE_OCCLUSION, 0);
      d12p_dbt_draw(cl, rs, test, NULL, &depth, 0);
      cl->lpVtbl->EndQuery(cl, qheap, D3D12_QUERY_TYPE_OCCLUSION, 0);
      cl->lpVtbl->ResolveQueryData(cl, qheap, D3D12_QUERY_TYPE_OCCLUSION, 0, 1, qrb, 0);
      close_hr = cl->lpVtbl->Close(cl);
      d12p_cmd_execute_wait(dev, pass.queue, cl, &run);
      if (SUCCEEDED(close_hr) && run.wait == WAIT_OBJECT_0) {
         D3D12_RANGE all = { 0, 8 };
         void *p = NULL;
         read_hr = qrb->lpVtbl->Map(qrb, 0, &all, &p);
         if (SUCCEEDED(read_hr) && p != NULL) {
            memcpy(&samples, p, sizeof(samples));
            qrb->lpVtbl->Unmap(qrb, 0, NULL);
         } else if (SUCCEEDED(read_hr)) {
            read_hr = E_FAIL;
         }
      }
   }
   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   printf(D12P_DBT_TAG " a%u test=dbt_occlusion samples=%llu expected=512 close_hr=0x%08lx wait=%lu "
          "read_hr=0x%08lx removed=0x%08lx\n",
          idx, (unsigned long long)samples, (unsigned long)close_hr, (unsigned long)run.wait,
          (unsigned long)read_hr, (unsigned long)removed);
   if (FAILED(hr))
      d12p_dbt_setup_why(stage, hr, why, sizeof(why));
   else if (!d12p_dbt_run_result(close_hr, &run, removed, why, sizeof(why)))
      ;
   else if (FAILED(read_hr) || samples != 512)
      snprintf(why, sizeof(why), "object=occlusion_query read_hr=0x%08lx samples=%llu expected=512",
               (unsigned long)read_hr, (unsigned long long)samples);
   if (qrb != NULL)   qrb->lpVtbl->Release(qrb);
   if (qheap != NULL) qheap->lpVtbl->Release(qheap);
   if (test != NULL)  test->lpVtbl->Release(test);
   if (prep != NULL)  prep->lpVtbl->Release(prep);
   if (rs != NULL)    rs->lpVtbl->Release(rs);
   if (list1 != NULL) list1->lpVtbl->Release(list1);
   d12p_dbt_depth_destroy(&depth);
   d12p_draw_pass_destroy(&pass);
   d12p_test("dbt_occlusion", why[0] == '\0', why);
}

static void
d12p_dbt_no_dsv(unsigned idx, ID3D12Device *dev)
{
   D12P_DRAW_PASS pass;
   D12P_DBT_TARGET target;
   D12P_DBT_IMAGE image;
   D12P_CMD_RUN run;
   ID3D12GraphicsCommandList1 *list1 = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   const char *stage = "root_signature";
   HRESULT hr = S_OK, close_hr = E_FAIL, read_hr = E_FAIL, removed;
   unsigned columns = 0, partial = 0, mismatch = D12P_DBT_PIXELS, first = D12P_DBT_PIXELS;
   char why[256] = "";
   ID3D12GraphicsCommandList *cl;

   memset(&pass, 0, sizeof(pass));
   memset(&run, 0, sizeof(run));
   run.wait = WAIT_FAILED;
   hr = d12p_dbt_root(dev, 0, &rs);
   if (SUCCEEDED(hr)) {
      stage = "no_dsv_pso";
      hr = d12p_dbt_pso(dev, rs, d12p_dbt_find("dbt_color_ps"), 1, 1, 1, 0,
                        D3D12_DEPTH_WRITE_MASK_ZERO, D3D12_COMPARISON_FUNC_ALWAYS, 1, DXGI_FORMAT_UNKNOWN, &pso);
   }
   if (SUCCEEDED(hr))
      hr = d12p_dbt_target_create(dev, 1, &target, &stage);
   if (SUCCEEDED(hr)) {
      stage = "direct_pass";
      hr = d12p_draw_pass_create(dev, &pass);
   }
   if (SUCCEEDED(hr)) {
      stage = "command_list1";
      hr = pass.list->lpVtbl->QueryInterface(pass.list, &IID_ID3D12GraphicsCommandList1, (void **)&list1);
   }
   if (SUCCEEDED(hr)) {
      cl = pass.list;
      d12p_compute_transition(cl, target.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
      d12p_dbt_clear(cl, &target, NULL, 0.0f);
      list1->lpVtbl->OMSetDepthBounds(list1, 0.25f, 0.75f);
      d12p_dbt_draw(cl, rs, pso, &target, NULL, 0);
      d12p_dbt_color_copy(cl, &target);
      close_hr = cl->lpVtbl->Close(cl);
      d12p_cmd_execute_wait(dev, pass.queue, cl, &run);
      if (SUCCEEDED(close_hr) && run.wait == WAIT_OBJECT_0)
         read_hr = d12p_dbt_read(&target, &image);
      if (SUCCEEDED(read_hr)) {
         columns = d12p_dbt_columns(&image, &partial);
         mismatch = d12p_dbt_mismatch(&image, 0, 63, &first);
      }
   }
   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   printf(D12P_DBT_TAG " a%u test=dbt_no_dsv dsv_format=UNKNOWN columns=%u partial=%u mismatch=%u "
          "close_hr=0x%08lx wait=%lu read_hr=0x%08lx removed=0x%08lx\n",
          idx, columns, partial, mismatch, (unsigned long)close_hr, (unsigned long)run.wait,
          (unsigned long)read_hr, (unsigned long)removed);
   if (FAILED(hr))
      d12p_dbt_setup_why(stage, hr, why, sizeof(why));
   else if (!d12p_dbt_run_result(close_hr, &run, removed, why, sizeof(why)))
      ;
   else if (FAILED(read_hr) || mismatch || partial)
      snprintf(why, sizeof(why), "object=no_dsv_target read_hr=0x%08lx mismatch=%u partial=%u first=%u",
               (unsigned long)read_hr, mismatch, partial, first);
   if (pso != NULL)    pso->lpVtbl->Release(pso);
   if (rs != NULL)     rs->lpVtbl->Release(rs);
   if (list1 != NULL)  list1->lpVtbl->Release(list1);
   d12p_dbt_target_destroy(&target);
   d12p_draw_pass_destroy(&pass);
   d12p_test("dbt_no_dsv", why[0] == '\0', why);
}

static HRESULT
d12p_dbt_read_u32(ID3D12Resource *rb, UINT32 *value)
{
   D3D12_RANGE all = { 0, 4 };
   void *p = NULL;
   HRESULT hr = rb->lpVtbl->Map(rb, 0, &all, &p);
   if (FAILED(hr) || p == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   memcpy(value, p, 4);
   rb->lpVtbl->Unmap(rb, 0, NULL);
   return S_OK;
}

static HRESULT
d12p_dbt_read_depth_average(const D12P_DBT_DEPTH *d, double *average)
{
   D3D12_RANGE all;
   void *p = NULL;
   HRESULT hr;
   double sum = 0.0;

   all.Begin = 0;
   all.End = (SIZE_T)d->total;
   hr = d->rb->lpVtbl->Map(d->rb, 0, &all, &p);
   if (FAILED(hr) || p == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   for (unsigned y = 0; y < D12P_DBT_H; y++) {
      for (unsigned x = 0; x < D12P_DBT_W; x++) {
         float v;
         memcpy(&v, (const unsigned char *)p + (SIZE_T)d->fp.Offset + (SIZE_T)y * d->fp.Footprint.RowPitch +
                       (SIZE_T)x * 4u, sizeof(v));
         sum += v;
      }
   }
   d->rb->lpVtbl->Unmap(d->rb, 0, NULL);
   *average = sum / D12P_DBT_PIXELS;
   return S_OK;
}

static void
d12p_dbt_early(unsigned idx, ID3D12Device *dev)
{
   D12P_DRAW_PASS pass;
   D12P_DBT_TARGET target;
   D12P_DBT_DEPTH depth;
   D12P_DBT_IMAGE image;
   D12P_CMD_RUN run;
   ID3D12GraphicsCommandList1 *list1 = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   ID3D12Resource *counter = NULL, *upload = NULL, *counter_rb = NULL;
   const char *stage = "root_signature";
   HRESULT hr = S_OK, close_hr = E_FAIL, read_hr = E_FAIL, depth_hr = E_FAIL, counter_hr = E_FAIL, removed;
   unsigned columns = 0, partial = 0;
   UINT32 count = 0xffffffffu;
   double average = -1.0;
   char why[256] = "";
   ID3D12GraphicsCommandList *cl;

   memset(&pass, 0, sizeof(pass));
   memset(&run, 0, sizeof(run));
   run.wait = WAIT_FAILED;
   hr = d12p_dbt_root(dev, 1, &rs);
   if (SUCCEEDED(hr)) {
      stage = "early_pso";
      hr = d12p_dbt_pso(dev, rs, d12p_dbt_find("dbt_early_ps"), 1, 1, 1, 1,
                        D3D12_DEPTH_WRITE_MASK_ALL, D3D12_COMPARISON_FUNC_LESS, 1, DXGI_FORMAT_D32_FLOAT, &pso);
   }
   if (SUCCEEDED(hr))
      hr = d12p_dbt_target_create(dev, 1, &target, &stage);
   if (SUCCEEDED(hr))
      hr = d12p_dbt_depth_create(dev, 1, 1, &depth, &stage);
   if (SUCCEEDED(hr)) {
      stage = "counter_buffer";
      hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, 4, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, &counter);
   }
   if (SUCCEEDED(hr)) {
      const UINT32 zero = 0;
      stage = "counter_upload";
      hr = d12p_draw_upload(dev, &zero, 4, &upload);
   }
   if (SUCCEEDED(hr)) {
      stage = "counter_readback";
      hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, 4, D3D12_RESOURCE_FLAG_NONE, &counter_rb);
   }
   if (SUCCEEDED(hr)) {
      stage = "direct_pass";
      hr = d12p_draw_pass_create(dev, &pass);
   }
   if (SUCCEEDED(hr)) {
      stage = "command_list1";
      hr = pass.list->lpVtbl->QueryInterface(pass.list, &IID_ID3D12GraphicsCommandList1, (void **)&list1);
   }
   if (SUCCEEDED(hr)) {
      cl = pass.list;
      d12p_compute_transition(cl, target.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
      d12p_compute_transition(cl, depth.tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_DEPTH_WRITE);
      cl->lpVtbl->CopyBufferRegion(cl, counter, 0, upload, 0, 4);
      d12p_compute_transition(cl, counter, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
      d12p_dbt_clear(cl, &target, &depth, 0.5f);
      list1->lpVtbl->OMSetDepthBounds(list1, 0.4f, 0.6f);
      cl->lpVtbl->SetGraphicsRootSignature(cl, rs);
      cl->lpVtbl->SetGraphicsRootUnorderedAccessView(cl, 0, counter->lpVtbl->GetGPUVirtualAddress(counter));
      d12p_dbt_draw(cl, rs, pso, &target, &depth, 1);
      d12p_dbt_color_copy(cl, &target);
      d12p_compute_transition(cl, depth.tex, D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_COPY_SOURCE);
      d12p_dbt_copy_texture(cl, depth.rb, depth.tex, &depth.fp);
      d12p_compute_transition(cl, counter, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
      cl->lpVtbl->CopyBufferRegion(cl, counter_rb, 0, counter, 0, 4);
      close_hr = cl->lpVtbl->Close(cl);
      d12p_cmd_execute_wait(dev, pass.queue, cl, &run);
      if (SUCCEEDED(close_hr) && run.wait == WAIT_OBJECT_0) {
         read_hr = d12p_dbt_read(&target, &image);
         depth_hr = d12p_dbt_read_depth_average(&depth, &average);
         counter_hr = d12p_dbt_read_u32(counter_rb, &count);
      }
      if (SUCCEEDED(read_hr))
         columns = d12p_dbt_columns(&image, &partial);
   }
   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   printf(D12P_DBT_TAG " a%u test=dbt_early INFO columns=%u depth_average=%.9f counter=%lu partial=%u "
          "close_hr=0x%08lx wait=%lu color_hr=0x%08lx depth_hr=0x%08lx counter_hr=0x%08lx removed=0x%08lx\n",
          idx, columns, average, (unsigned long)count, partial, (unsigned long)close_hr, (unsigned long)run.wait,
          (unsigned long)read_hr, (unsigned long)depth_hr, (unsigned long)counter_hr, (unsigned long)removed);
   if (FAILED(hr))
      d12p_dbt_setup_why(stage, hr, why, sizeof(why));
   else if (!d12p_dbt_run_result(close_hr, &run, removed, why, sizeof(why)))
      ;
   else if (FAILED(read_hr) || FAILED(depth_hr) || FAILED(counter_hr))
      snprintf(why, sizeof(why), "object=early_readback color_hr=0x%08lx depth_hr=0x%08lx counter_hr=0x%08lx",
               (unsigned long)read_hr, (unsigned long)depth_hr, (unsigned long)counter_hr);
   if (counter_rb != NULL) counter_rb->lpVtbl->Release(counter_rb);
   if (upload != NULL)     upload->lpVtbl->Release(upload);
   if (counter != NULL)    counter->lpVtbl->Release(counter);
   if (pso != NULL)        pso->lpVtbl->Release(pso);
   if (rs != NULL)         rs->lpVtbl->Release(rs);
   if (list1 != NULL)      list1->lpVtbl->Release(list1);
   d12p_dbt_target_destroy(&target);
   d12p_dbt_depth_destroy(&depth);
   d12p_draw_pass_destroy(&pass);
   /* 三项读数是观察结果；执行与读回成功即计入 pass，不以参考实现的数值判定。 */
   d12p_test("dbt_early", why[0] == '\0', why);
}

static const D12P_SUBTEST d12p_dbt_tests[] = {
   { "dbt_mid", d12p_dbt_mid, NULL },
   { "dbt_full", d12p_dbt_full, NULL },
   { "dbt_inverted", d12p_dbt_inverted, NULL },
   { "dbt_nan", d12p_dbt_nan, NULL },
   { "dbt_left", d12p_dbt_left, NULL },
   { "dbt_exact_edge", d12p_dbt_exact, NULL },
   { "dbt_dynamic", d12p_dbt_dynamic, NULL },
   { "dbt_bundle", d12p_dbt_bundle, NULL },
   { "dbt_msaa4", d12p_dbt_msaa4, NULL },
   { "dbt_occlusion", d12p_dbt_occlusion, NULL },
   { "dbt_no_dsv", d12p_dbt_no_dsv, NULL },
   { "dbt_early", d12p_dbt_early, NULL },
};

static int d12p_dbt_gate(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx);
static const D12P_GROUP d12p_dbt_group = {
   d12p_dbt_tests, (unsigned)(sizeof(d12p_dbt_tests) / sizeof(d12p_dbt_tests[0])), d12p_dbt_gate,
};

static int
d12p_dbt_gate(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   D3D12_FEATURE_DATA_D3D12_OPTIONS2 options;
   HRESULT hr;
   int supported;

   (void)ctx;
   memset(&options, 0, sizeof(options));
   hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS2, &options, (UINT)sizeof(options));
   supported = SUCCEEDED(hr) && options.DepthBoundsTestSupported;
   printf(D12P_DBT_TAG " a%u test=dbt_caps feature=OPTIONS2 field=DepthBoundsTestSupported hr=0x%08lx value=%u\n",
          idx, (unsigned long)hr, (unsigned)options.DepthBoundsTestSupported);
   if (!supported)
      d12p_gfx_skip_all(idx, (unsigned long)hr,
                        "reason=caps object=OPTIONS2 field=DepthBoundsTestSupported value=0", &d12p_dbt_group);
   return supported;
}

#endif
