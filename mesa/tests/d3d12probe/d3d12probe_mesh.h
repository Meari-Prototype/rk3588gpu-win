/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_mesh.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-ADV-MESH
 *
 * d3d12probe 的 -mesh 组：网格着色器与放大着色器。
 *
 * 本文件由 d3d12probe.c 在 d3d12probe_x12.h 之后包含一次，不单独编译。用那里的判定
 * （d12p_test、d12p_test_skip）、图形组共用的运行器（d12p_gfx_run_group_checked）、
 * 三种缺省状态（d12p_gfx_default_*）、空根签名（d12p_pso_fill_empty、d12p_pso_open_rs）、
 * -draw 的命令三件套（d12p_draw_pass_create）与期望颜色的回调类型（D12P_DRAW_WANT）、
 * -x12 的多层渲染目标与回读（d12p_x12_target_create、d12p_x12_copy）、整张的视口与
 * 裁剪框（d12p_x12_vp_setup）与管线状态流的子对象类型（d3d12probe_x12.h 的视图实例化一节），
 * 以及执行与等待（d12p_cmd_execute_wait）。本组的着色器在 d3d12probe_mesh_dxil.h（HLSL 在
 * hlsl\mesh_*.hlsl，由 gen-pso-dxil.ps1 -Set mesh 生成）。
 *
 * API 的用法参照 vkd3d-proton 的 tests\d3d12_mesh_shader.c：网格管线只能经
 * ID3D12Device2::CreatePipelineState 的管线状态流建立（流里带 MS 与可选的 AS 子对象，
 * 不带顶点、外壳、域、几何段与输入布局），绘制用 ID3D12GraphicsCommandList6::DispatchMesh。
 *
 * 全部离屏：64×64 的 R8G8B8A8_UNORM 目标，清屏色 (20,20,30,255)，录完拷进回读缓冲逐像素
 * 比对（每通道容差 1），不建窗口、不在屏幕上画任何内容。期望的格号与颜色按
 * 下面的算式算出，写在下面的表里。
 *   mesh_caps   读 OPTIONS7.MeshShaderTier、OPTIONS9.MeshShaderPipelineStatsSupported、
 *               OPTIONS12.MSPrimitivesPipelineStatisticIncludesCulledPrimitives，打印取值；
 *               三次查询都成功为通过，取值只记录。
 *   ms_tri      网格 + 像素，DispatchMesh(1,1,1)，4 顶点 2 三角画 x[8,24) y[8,24)，
 *               颜色 (40,200,70)。
 *   ms_grid     DispatchMesh(4,2,3)，组 (x,y,z) 画第 x+4y+8z 个 8×8 格。
 *   ms_perprim  每图元颜色与 SV_PrimitiveID：图元 0 (200,40,40)、图元 1 (40,40,200)；像素段
 *               读到的颜色与图元号不对应时画红色。
 *   ms_cull     4 个方块，第 2、4 个的图元写 SV_CullPrimitive = true，这两块为清屏色。
 *   as_ms       放大 + 网格 + 像素，DispatchMesh(2,2,1)；放大组 32 个线程，payload 写组线性号
 *               t，派生 DispatchMesh(2,1,1)；网格组画第 2t + SV_GroupID.x 格。
 *   as_order    DispatchMesh(3,1,1) 个放大组各派生一个网格组，都画同一块，颜色按组号；
 *               放大组按 (x,y,z) 次序退出光栅化，方块是最后退出的组 2 的颜色。
 *   ei_mesh     只含 DISPATCH_MESH 的命令签名（步长 12）录两遍：三条 (1,1,1) 画第 0 格；
 *               三条 (4,2,3) 配计数缓冲 2、MaxCommandCount 3 画满 24 格。
 *   ei_mesh_root 签名为"根常量 + DISPATCH_MESH"（步长 16），两条记录的根常量是格号 0、1。
 *   stats1      PIPELINE_STATISTICS1 查询包住一次 as_ms，记录 ASInvocations、MSInvocations、
 *               MSPrimitives；OPTIONS9 报不支持时只记录读数。
 *   vi_mesh     视图实例化两个视图、两层渲染目标，网格段按 SV_ViewID 选颜色。
 *   pred_mesh   SetPredication 与 NOT_EQUAL_ZERO：非 0 的缓冲跳过画第 0 格的一次网格绘制，
 *               值为 0 的缓冲执行画第 1 格的一次。
 * 判定区域：每个着色矩形内缩 1 像素的部分判该色，矩形自身最外一圈像素不判，矩形以外判
 * 清屏色。矩形的边落在整数像素线上，最外一圈像素的覆盖由光栅化规则决定，不在本组核对
 * 之列；矩形外紧邻的像素中心离边 0.5 像素，不被覆盖，照常判清屏色。
 *
 * 组的第一行（stage=caps）打印三项能力。MeshShaderTier 为 0（含 OPTIONS7 查询失败）时每项
 * 打 TEST <名> SKIP a<n> reason=mesh_tier_0，不计入 RESULT 的 pass 与 fail；OPTIONS7 查询
 * 失败时 mesh_caps 判 FAIL。每一项都给出结果：建对象失败也判 FAIL，原因写出对象与返回值；
 * 子测试一行判定都没有时由运行器记 FAIL reason=no_result（d12p_gfx_run_group_checked）。
 * 不符时另打前 D12P_MESH_SHOW_BAD 处不符的像素（stage=pixel）。
 *
 * 追加子测试：在 d12p_mesh_tests 表末尾加一行。只有一次 DispatchMesh、一层目标、空根签名
 * 的项写一个 D12P_MESH_DRAW 交给 d12p_mesh_draw_run；其余项用同一组积木自己录：
 * d12p_mesh_pso_create（管线状态流，可带视图实例化）、d12p_mesh_pass_create（直接列表与
 * 列表 6）、d12p_mesh_begin（清屏与绑定）、d12p_mesh_run（执行与等待）、d12p_mesh_judge
 * （逐像素比对）与 d12p_mesh_rects_set（按矩形表给期望）。间接执行的两项另用
 * d12p_mesh_signature 建命令签名、d12p_draw_upload 建参数缓冲；根常量由
 * d12p_mesh_root_rs 建，谓词缓冲按默认堆加拷贝与状态转换建（SetPredication 要求缓冲在
 * PREDICATION 状态）。
 */
#ifndef D12PROBE_MESH_H
#define D12PROBE_MESH_H

#include "d3d12probe_mesh_dxil.h"

/* 明细行的前缀 */
#define D12P_MESH_TAG "D12P-MESH"

/* 每次比对最多打出的不符像素数 */
#define D12P_MESH_SHOW_BAD 4u

/* 清屏色（R8G8B8A8_UNORM 的字节与清除用的浮点值；20/255 等量化回去不变） */
static const unsigned char d12p_mesh_clear[4] = { 20, 20, 30, 255 };
static const float d12p_mesh_clear_f[4] = { 20.0f / 255.0f, 20.0f / 255.0f, 30.0f / 255.0f, 1.0f };

/* ms_tri 与 ms_cull 的颜色 */
static const unsigned char d12p_mesh_green[4] = { 40, 200, 70, 255 };
/* ms_perprim 两个图元的颜色 */
static const unsigned char d12p_mesh_prim0[4] = { 200, 40, 40, 255 };
static const unsigned char d12p_mesh_prim1[4] = { 40, 40, 200, 255 };

/* as_order 三个放大组的颜色，按组号 t。组 2 最后退出光栅化，方块是它的颜色。 */
static const unsigned char d12p_mesh_order_colors[3][4] = {
   { 200, 40, 40, 255 },
   { 40, 200, 40, 255 },
   { 40, 40, 200, 255 },
};

/* 8×8 格的期望：格号与颜色。格号 c 的左上角在像素 ((c % 8) * 8, (c / 8) * 8)。 */
typedef struct D12P_MESH_CELL {
   unsigned cell;
   unsigned char rgba[4];
} D12P_MESH_CELL;

/* ms_grid：DispatchMesh(4,2,3)，组 (x,y,z) 画第 x+4y+8z 格，
 * 颜色 (40+50x, 40+100y, 40+70z) */
static const D12P_MESH_CELL d12p_mesh_grid_cells[24] = {
   { 0, { 40, 40, 40, 255 } },    { 1, { 90, 40, 40, 255 } },    { 2, { 140, 40, 40, 255 } },
   { 3, { 190, 40, 40, 255 } },   { 4, { 40, 140, 40, 255 } },   { 5, { 90, 140, 40, 255 } },
   { 6, { 140, 140, 40, 255 } },  { 7, { 190, 140, 40, 255 } },  { 8, { 40, 40, 110, 255 } },
   { 9, { 90, 40, 110, 255 } },   { 10, { 140, 40, 110, 255 } }, { 11, { 190, 40, 110, 255 } },
   { 12, { 40, 140, 110, 255 } }, { 13, { 90, 140, 110, 255 } }, { 14, { 140, 140, 110, 255 } },
   { 15, { 190, 140, 110, 255 } }, { 16, { 40, 40, 180, 255 } }, { 17, { 90, 40, 180, 255 } },
   { 18, { 140, 40, 180, 255 } }, { 19, { 190, 40, 180, 255 } }, { 20, { 40, 140, 180, 255 } },
   { 21, { 90, 140, 180, 255 } }, { 22, { 140, 140, 180, 255 } }, { 23, { 190, 140, 180, 255 } },
};

/* as_ms：组 t=x+2y 派生 (2,1,1)；格号 2t+m，颜色
 * (40+50t, 40+100m, 70) */
static const D12P_MESH_CELL d12p_mesh_asms_cells[8] = {
   { 0, { 40, 40, 70, 255 } },  { 1, { 40, 140, 70, 255 } },  { 2, { 90, 40, 70, 255 } },
   { 3, { 90, 140, 70, 255 } }, { 4, { 140, 40, 70, 255 } }, { 5, { 140, 140, 70, 255 } },
   { 6, { 190, 40, 70, 255 } }, { 7, { 190, 140, 70, 255 } },
};

/* ---- 着色器容器 ------------------------------------------------------------ */

static const struct d12p_pso_dxil *
d12p_mesh_find(const char *name)
{
   for (unsigned i = 0; i < d12p_mesh_dxil_count; i++) {
      if (strcmp(d12p_mesh_dxil_table[i].name, name) == 0)
         return &d12p_mesh_dxil_table[i];
   }
   return NULL;
}

/* ---- 设备回答的能力 --------------------------------------------------------
 * 三次查询各记 hr；查询失败的项按 0 记。 */

typedef struct D12P_MESH_CAPS {
   HRESULT opt7_hr, opt9_hr, opt12_hr;
   unsigned tier;          /* OPTIONS7.MeshShaderTier：0 或 10（TIER_1） */
   unsigned stats;         /* OPTIONS9.MeshShaderPipelineStatsSupported */
   int culled;             /* OPTIONS12.MSPrimitivesPipelineStatisticIncludesCulledPrimitives（三态 -1/0/1） */
   unsigned view_inst_tier; /* OPTIONS3.ViewInstancingTier，视图实例化的项用 */
   HRESULT opt3_hr;
} D12P_MESH_CAPS;

static D12P_MESH_CAPS g_mesh_caps;

static int
d12p_mesh_gate(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   D3D12_FEATURE_DATA_D3D12_OPTIONS7 o7;
   D3D12_FEATURE_DATA_D3D12_OPTIONS9 o9;
   D3D12_FEATURE_DATA_D3D12_OPTIONS12 o12;
   D3D12_FEATURE_DATA_D3D12_OPTIONS3 o3;

   (void)ctx;
   memset(&g_mesh_caps, 0, sizeof(g_mesh_caps));
   memset(&o7, 0, sizeof(o7));
   memset(&o9, 0, sizeof(o9));
   memset(&o12, 0, sizeof(o12));
   memset(&o3, 0, sizeof(o3));
   g_mesh_caps.opt7_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS7, &o7, (UINT)sizeof(o7));
   g_mesh_caps.opt9_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS9, &o9, (UINT)sizeof(o9));
   g_mesh_caps.opt12_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS12, &o12, (UINT)sizeof(o12));
   g_mesh_caps.opt3_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS3, &o3, (UINT)sizeof(o3));
   if (SUCCEEDED(g_mesh_caps.opt7_hr))
      g_mesh_caps.tier = (unsigned)o7.MeshShaderTier;
   if (SUCCEEDED(g_mesh_caps.opt9_hr))
      g_mesh_caps.stats = o9.MeshShaderPipelineStatsSupported ? 1u : 0u;
   if (SUCCEEDED(g_mesh_caps.opt12_hr))
      g_mesh_caps.culled = (int)o12.MSPrimitivesPipelineStatisticIncludesCulledPrimitives;
   if (SUCCEEDED(g_mesh_caps.opt3_hr))
      g_mesh_caps.view_inst_tier = (unsigned)o3.ViewInstancingTier;

   printf(D12P_MESH_TAG " a%u test=caps stage=caps opt7_hr=0x%08lx mesh_shader_tier=%u opt9_hr=0x%08lx "
          "mesh_shader_pipeline_stats=%u opt12_hr=0x%08lx ms_primitives_include_culled=%d opt3_hr=0x%08lx "
          "view_instancing_tier=%u\n",
          idx, (unsigned long)g_mesh_caps.opt7_hr, g_mesh_caps.tier, (unsigned long)g_mesh_caps.opt9_hr,
          g_mesh_caps.stats, (unsigned long)g_mesh_caps.opt12_hr, g_mesh_caps.culled,
          (unsigned long)g_mesh_caps.opt3_hr, g_mesh_caps.view_inst_tier);
   return 1;
}

/* 各项的共同前提：MeshShaderTier 不为 0。返回 0 时已打 SKIP 行（经 d12p_test_skip，运行器
 * 靠它分得清"跳过"与"没有结果"）。 */
static int
d12p_mesh_ready(unsigned idx, const char *test)
{
   if (g_mesh_caps.tier == 0u) {
      d12p_test_skip(test, idx, "mesh_tier_0");
      return 0;
   }
   return 1;
}

/* 收尾判定：本项还没有打过判定行（TEST 或 SKIP）时按 ok 判定并计入 RESULT。 */
static void
d12p_mesh_finish(const char *test, int ok, const char *why)
{
   if (!g_test_reported)
      d12p_test(test, ok, why);
}

/* ---- 期望颜色 --------------------------------------------------------------
 * 期望写成着色矩形表：像素落在某个矩形内缩 1 像素的部分时判该色；落在某个矩形自身最外
 * 一圈时不判；不在任何矩形内时判清屏色。矩形用像素坐标，左闭右开。 */

#define D12P_MESH_MAX_RECTS 32u

typedef struct D12P_MESH_RECT {
   unsigned x0, y0, x1, y1;
   unsigned char rgba[4];
} D12P_MESH_RECT;

static D12P_MESH_RECT g_mesh_rects[D12P_MESH_MAX_RECTS];
static unsigned g_mesh_nrects;

static void
d12p_mesh_rects_clear(void)
{
   g_mesh_nrects = 0;
}

static void
d12p_mesh_rects_add(unsigned x0, unsigned y0, unsigned x1, unsigned y1, const unsigned char rgba[4])
{
   if (g_mesh_nrects >= D12P_MESH_MAX_RECTS)
      return;
   g_mesh_rects[g_mesh_nrects].x0 = x0;
   g_mesh_rects[g_mesh_nrects].y0 = y0;
   g_mesh_rects[g_mesh_nrects].x1 = x1;
   g_mesh_rects[g_mesh_nrects].y1 = y1;
   memcpy(g_mesh_rects[g_mesh_nrects].rgba, rgba, 4);
   g_mesh_nrects++;
}

/* 按格表给期望：每格一个 8×8 矩形 */
static void
d12p_mesh_rects_set_cells(const D12P_MESH_CELL *cells, unsigned n)
{
   d12p_mesh_rects_clear();
   for (unsigned i = 0; i < n; i++) {
      const unsigned x0 = (cells[i].cell % 8u) * 8u;
      const unsigned y0 = (cells[i].cell / 8u) * 8u;

      d12p_mesh_rects_add(x0, y0, x0 + 8u, y0 + 8u, cells[i].rgba);
   }
}

static int
d12p_mesh_want_rects(unsigned x, unsigned y, unsigned char rgba[4])
{
   for (unsigned i = 0; i < g_mesh_nrects; i++) {
      const D12P_MESH_RECT *r = &g_mesh_rects[i];

      if (x >= r->x0 + 1u && x + 1u < r->x1 && y >= r->y0 + 1u && y + 1u < r->y1) {
         memcpy(rgba, r->rgba, 4);
         return 1;
      }
   }
   for (unsigned i = 0; i < g_mesh_nrects; i++) {
      const D12P_MESH_RECT *r = &g_mesh_rects[i];

      if (x >= r->x0 && x < r->x1 && y >= r->y0 && y < r->y1)
         return 0;
   }
   memcpy(rgba, d12p_mesh_clear, 4);
   return 1;
}

/* ms_perprim：方块 x[8,40) y[8,40) 沿左上到右下的对角线分成两半。右上半（像素中心
 * 相对左上角 dx > dy）是图元 0，左下半是图元 1。像素中心恰在对角线上（dx == dy，即两图元
 * 的公共边上）的像素与方块自身最外一圈像素不判，方块以外判清屏色。 */
static int
d12p_mesh_want_perprim(unsigned x, unsigned y, unsigned char rgba[4])
{
   if (x >= 9u && x < 39u && y >= 9u && y < 39u) {
      const float d = ((float)x + 0.5f - 8.0f) - ((float)y + 0.5f - 8.0f);

      if (d > 0.5f) {
         memcpy(rgba, d12p_mesh_prim0, 4);
         return 1;
      }
      if (d < -0.5f) {
         memcpy(rgba, d12p_mesh_prim1, 4);
         return 1;
      }
      return 0;
   }
   if (x >= 8u && x < 40u && y >= 8u && y < 40u)
      return 0;
   memcpy(rgba, d12p_mesh_clear, 4);
   return 1;
}

/* ---- 管线状态流 ------------------------------------------------------------
 * 子对象沿用 -x12 视图实例化一节的子对象类型（"类型在前、数据在后"，按 8 字节对齐，与 SDK 的
 * CD3DX12_PIPELINE_STATE_STREAM_SUBOBJECT 同一布局）。每个子对象的大小都是 8 的整数倍，
 * 按次序首尾相接写进一段 8 字节对齐的缓冲，即是运行时要的流，可选的子对象（放大段、
 * 像素段、视图实例化）不用时就不写。 */

#define D12P_MESH_STREAM_QWORDS 128u

typedef struct D12P_MESH_STREAM {
   UINT64 q[D12P_MESH_STREAM_QWORDS];
   size_t used; /* 已写的字节数 */
   int overflow;
} D12P_MESH_STREAM;

static void
d12p_mesh_stream_add(D12P_MESH_STREAM *s, const void *sub, size_t size)
{
   if (s->used + size > sizeof(s->q)) {
      s->overflow = 1;
      return;
   }
   memcpy((unsigned char *)s->q + s->used, sub, size);
   s->used += size;
}

/* 一份网格管线的参数。as、ps 可为空（不带这一段）；ms 必须给出。vi 为空时不带视图实例化
 * 子对象。渲染目标固定为一个 R8G8B8A8_UNORM，没有深度模板，剔除关，混合与深度都关。 */
typedef struct D12P_MESH_DESC {
   const struct d12p_pso_dxil *as;
   const struct d12p_pso_dxil *ms;
   const struct d12p_pso_dxil *ps;
   const D3D12_VIEW_INSTANCING_DESC *vi;
} D12P_MESH_DESC;

static HRESULT
d12p_mesh_pso_create(ID3D12Device *dev, ID3D12RootSignature *rs, const D12P_MESH_DESC *d, ID3D12PipelineState **pso)
{
   ID3D12Device2 *dev2 = NULL;
   D12P_MESH_STREAM s;
   D3D12_PIPELINE_STATE_STREAM_DESC desc;
   D12P_X12_SUB_RS sub_rs;
   D12P_X12_SUB_VS sub_as, sub_ms;
   D12P_X12_SUB_PS sub_ps;
   D12P_X12_SUB_BLEND sub_blend;
   D12P_X12_SUB_RAST sub_rast;
   D12P_X12_SUB_DEPTH sub_depth;
   D12P_X12_SUB_RTV sub_rtv;
   D12P_X12_SUB_DSV sub_dsv;
   D12P_X12_SUB_SAMPLE sub_sample;
   D12P_X12_SUB_UINT sub_mask;
   D12P_X12_SUB_VI sub_vi;
   HRESULT hr;

   *pso = NULL;
   if (d->ms == NULL)
      return E_INVALIDARG;
   hr = dev->lpVtbl->QueryInterface(dev, &IID_ID3D12Device2, (void **)&dev2);
   if (FAILED(hr) || dev2 == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   memset(&s, 0, sizeof(s));

   memset(&sub_rs, 0, sizeof(sub_rs));
   sub_rs.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_ROOT_SIGNATURE;
   sub_rs.rs = rs;
   d12p_mesh_stream_add(&s, &sub_rs, sizeof(sub_rs));
   if (d->as != NULL) {
      memset(&sub_as, 0, sizeof(sub_as));
      sub_as.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_AS;
      sub_as.vs.pShaderBytecode = d->as->bytes;
      sub_as.vs.BytecodeLength = d->as->size;
      d12p_mesh_stream_add(&s, &sub_as, sizeof(sub_as));
   }
   memset(&sub_ms, 0, sizeof(sub_ms));
   sub_ms.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_MS;
   sub_ms.vs.pShaderBytecode = d->ms->bytes;
   sub_ms.vs.BytecodeLength = d->ms->size;
   d12p_mesh_stream_add(&s, &sub_ms, sizeof(sub_ms));
   if (d->ps != NULL) {
      memset(&sub_ps, 0, sizeof(sub_ps));
      sub_ps.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS;
      sub_ps.ps.pShaderBytecode = d->ps->bytes;
      sub_ps.ps.BytecodeLength = d->ps->size;
      d12p_mesh_stream_add(&s, &sub_ps, sizeof(sub_ps));
   }
   memset(&sub_blend, 0, sizeof(sub_blend));
   sub_blend.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_BLEND;
   d12p_gfx_default_blend(&sub_blend.state);
   d12p_mesh_stream_add(&s, &sub_blend, sizeof(sub_blend));
   memset(&sub_rast, 0, sizeof(sub_rast));
   sub_rast.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RASTERIZER;
   d12p_gfx_default_rasterizer(&sub_rast.state);
   sub_rast.state.CullMode = D3D12_CULL_MODE_NONE;
   d12p_mesh_stream_add(&s, &sub_rast, sizeof(sub_rast));
   memset(&sub_depth, 0, sizeof(sub_depth));
   sub_depth.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL;
   d12p_gfx_default_depth_stencil(&sub_depth.state);
   sub_depth.state.DepthEnable = FALSE;
   sub_depth.state.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
   sub_depth.state.StencilEnable = FALSE;
   d12p_mesh_stream_add(&s, &sub_depth, sizeof(sub_depth));
   memset(&sub_rtv, 0, sizeof(sub_rtv));
   sub_rtv.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RENDER_TARGET_FORMATS;
   sub_rtv.formats.NumRenderTargets = 1;
   sub_rtv.formats.RTFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
   d12p_mesh_stream_add(&s, &sub_rtv, sizeof(sub_rtv));
   memset(&sub_dsv, 0, sizeof(sub_dsv));
   sub_dsv.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL_FORMAT;
   sub_dsv.format = DXGI_FORMAT_UNKNOWN;
   d12p_mesh_stream_add(&s, &sub_dsv, sizeof(sub_dsv));
   memset(&sub_sample, 0, sizeof(sub_sample));
   sub_sample.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_DESC;
   sub_sample.sample.Count = 1;
   sub_sample.sample.Quality = 0;
   d12p_mesh_stream_add(&s, &sub_sample, sizeof(sub_sample));
   memset(&sub_mask, 0, sizeof(sub_mask));
   sub_mask.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_MASK;
   sub_mask.value = 0xffffffffu;
   d12p_mesh_stream_add(&s, &sub_mask, sizeof(sub_mask));
   if (d->vi != NULL) {
      memset(&sub_vi, 0, sizeof(sub_vi));
      sub_vi.type = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_VIEW_INSTANCING;
      sub_vi.vi = *d->vi;
      d12p_mesh_stream_add(&s, &sub_vi, sizeof(sub_vi));
   }
   if (s.overflow) {
      dev2->lpVtbl->Release(dev2);
      return E_OUTOFMEMORY;
   }

   memset(&desc, 0, sizeof(desc));
   desc.SizeInBytes = s.used;
   desc.pPipelineStateSubobjectStream = s.q;
   hr = dev2->lpVtbl->CreatePipelineState(dev2, &desc, &IID_ID3D12PipelineState, (void **)pso);
   dev2->lpVtbl->Release(dev2);
   if (SUCCEEDED(hr) && *pso == NULL)
      hr = E_FAIL; /* 接口承诺成功却不给对象：按探针自身的错误记失败 */
   return hr;
}

/* ---- 命令签名、根常量与谓词缓冲 ----------------------------------------------
 * 间接执行的两项与谓词一项用：一份只有根常量的根签名、一份命令签名、按值建谓词缓冲。 */

/* 建一份 1.0 版根签名：一个根常量（b0 的 dwords 个双字，可见性 MESH），不带输入汇编
 * 标志。网格段从 b0 读格号。 */
static HRESULT
d12p_mesh_root_rs(ID3D12Device *dev, unsigned dwords, ID3D12RootSignature **rs, const char **stage)
{
   D3D12_ROOT_PARAMETER p;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;

   memset(&p, 0, sizeof(p));
   p.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
   p.ShaderVisibility = D3D12_SHADER_VISIBILITY_MESH;
   p.Constants.ShaderRegister = 0;
   p.Constants.RegisterSpace = 0;
   p.Constants.Num32BitValues = dwords;
   memset(&ver, 0, sizeof(ver));
   ver.Version = D3D_ROOT_SIGNATURE_VERSION_1_0;
   ver.Desc_1_0.NumParameters = 1;
   ver.Desc_1_0.pParameters = &p;
   ver.Desc_1_0.NumStaticSamplers = 0;
   ver.Desc_1_0.pStaticSamplers = NULL;
   ver.Desc_1_0.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;
   return d12p_pso_open_rs(dev, &ver, rs, stage);
}

/* 命令签名的一项：只给出类型。 */
static void
d12p_mesh_item(D3D12_INDIRECT_ARGUMENT_DESC *it, D3D12_INDIRECT_ARGUMENT_TYPE type)
{
   memset(it, 0, sizeof(*it));
   it->Type = type;
}

/* 命令签名的一项：根常量。 */
static void
d12p_mesh_item_const(D3D12_INDIRECT_ARGUMENT_DESC *it, UINT rp, UINT dest, UINT num)
{
   d12p_mesh_item(it, D3D12_INDIRECT_ARGUMENT_TYPE_CONSTANT);
   it->Constant.RootParameterIndex = rp;
   it->Constant.DestOffsetIn32BitValues = dest;
   it->Constant.Num32BitValuesToSet = num;
}

/* 建一份命令签名。改根参数的签名必须带根签名，不改的带 NULL（DirectX 规范
 * IndirectDrawing.md："The root signature must be specified if and only if the command
 * signature changes one of the root arguments"）。 */
static HRESULT
d12p_mesh_signature(ID3D12Device *dev, const D3D12_INDIRECT_ARGUMENT_DESC *items, UINT n, UINT stride,
                    ID3D12RootSignature *root, ID3D12CommandSignature **out)
{
   D3D12_COMMAND_SIGNATURE_DESC desc;
   HRESULT hr;

   memset(&desc, 0, sizeof(desc));
   desc.ByteStride = stride;
   desc.NumArgumentDescs = n;
   desc.pArgumentDescs = items;
   desc.NodeMask = 0;
   *out = NULL;
   hr = dev->lpVtbl->CreateCommandSignature(dev, &desc, root, &IID_ID3D12CommandSignature, (void **)out);
   return (SUCCEEDED(hr) && *out != NULL) ? hr : (FAILED(hr) ? hr : E_FAIL);
}

/* ei_mesh_root 的一条命令：根常量（格号）在前、三个组数在后，共 16 字节，等于签名的
 * 步长。 */
typedef struct D12P_MESH_ROOT_CMD {
   UINT cell;
   D3D12_DISPATCH_MESH_ARGUMENTS mesh;
} D12P_MESH_ROOT_CMD;

/* ---- 命令列表、录制、执行与比对 -------------------------------------------- */

/* 一张直接队列、分配器与列表，另取列表 6（DispatchMesh 在这一版接口上）。 */
typedef struct D12P_MESH_PASS {
   D12P_DRAW_PASS base;
   ID3D12GraphicsCommandList6 *list6;
} D12P_MESH_PASS;

static HRESULT
d12p_mesh_pass_create(ID3D12Device *dev, D12P_MESH_PASS *p)
{
   HRESULT hr;

   memset(p, 0, sizeof(*p));
   hr = d12p_draw_pass_create(dev, &p->base);
   if (FAILED(hr))
      return hr;
   hr = p->base.list->lpVtbl->QueryInterface(p->base.list, &IID_ID3D12GraphicsCommandList6, (void **)&p->list6);
   if (SUCCEEDED(hr) && p->list6 == NULL)
      hr = E_NOINTERFACE;
   return hr;
}

static void
d12p_mesh_pass_destroy(D12P_MESH_PASS *p)
{
   if (p->list6 != NULL)
      p->list6->lpVtbl->Release(p->list6);
   d12p_draw_pass_destroy(&p->base);
}

/* 绘制前的公共状态：目标从 COMMON 转到 RENDER_TARGET、绑 RTV 并清屏、一个整张的视口与
 * 裁剪框、根签名与管线状态。 */
static void
d12p_mesh_begin(ID3D12GraphicsCommandList *cl, const D12P_X12_TARGET *t, ID3D12RootSignature *rs,
                ID3D12PipelineState *pso)
{
   d12p_compute_transition(cl, t->tex, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_RENDER_TARGET);
   cl->lpVtbl->OMSetRenderTargets(cl, 1, &t->view, FALSE, NULL);
   cl->lpVtbl->ClearRenderTargetView(cl, t->view, d12p_mesh_clear_f, 0, NULL);
   d12p_x12_vp_setup(cl, 1);
   cl->lpVtbl->SetGraphicsRootSignature(cl, rs);
   cl->lpVtbl->SetPipelineState(cl, pso);
}

/* 关闭、执行、等待，打印运行行；返回 1 = 关闭、执行与等待都成功且设备未移除。 */
static int
d12p_mesh_run(unsigned idx, const char *test, ID3D12Device *dev, D12P_MESH_PASS *p, char *why, size_t whysz)
{
   D12P_CMD_RUN exec;
   const HRESULT close_hr = p->base.list->lpVtbl->Close(p->base.list);
   HRESULT removed;

   memset(&exec, 0, sizeof(exec));
   exec.wait = WAIT_FAILED;
   if (SUCCEEDED(close_hr))
      d12p_cmd_execute_wait(dev, p->base.queue, p->base.list, &exec);
   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   printf(D12P_MESH_TAG " a%u test=%s stage=run close_hr=0x%08lx fence_hr=0x%08lx wait=%lu removed=0x%08lx\n", idx,
          test, (unsigned long)close_hr, (unsigned long)exec.fence_hr, (unsigned long)exec.wait,
          (unsigned long)removed);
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

/* 读一层并按 want 逐像素比对（每通道容差 1），打印读回行；不符时另打前
 * D12P_MESH_SHOW_BAD 处不符的像素。返回 1 = 读回成功且不符数为 0。 */
static int
d12p_mesh_judge(unsigned idx, const char *test, const D12P_X12_TARGET *t, unsigned layer, D12P_DRAW_WANT want,
                char *why, size_t whysz)
{
   D3D12_RANGE all;
   void *p = NULL;
   HRESULT hr;
   unsigned judged = 0, mismatch = 0;

   if (t->rb == NULL || layer >= t->layers) {
      hr = E_INVALIDARG;
   } else {
      all.Begin = 0;
      all.End = (SIZE_T)t->total;
      hr = t->rb->lpVtbl->Map(t->rb, 0, &all, &p);
      if (SUCCEEDED(hr) && p == NULL)
         hr = E_FAIL;
   }
   if (SUCCEEDED(hr)) {
      for (unsigned y = 0; y < D12P_DRAW_SIZE; y++) {
         for (unsigned x = 0; x < D12P_DRAW_SIZE; x++) {
            unsigned char exp[4];
            const unsigned char *got = (const unsigned char *)p + (SIZE_T)t->fp[layer].Offset +
                                       (SIZE_T)y * t->fp[layer].Footprint.RowPitch + (SIZE_T)x * D12P_DRAW_BPP;
            int bad = 0;

            if (!want(x, y, exp))
               continue;
            judged++;
            for (unsigned c = 0; c < D12P_DRAW_BPP; c++) {
               const int d = (int)got[c] - (int)exp[c];

               if (d > 1 || d < -1)
                  bad = 1;
            }
            if (!bad)
               continue;
            if (mismatch < D12P_MESH_SHOW_BAD)
               printf(D12P_MESH_TAG " a%u test=%s stage=pixel layer=%u x=%u y=%u got=%u,%u,%u,%u want=%u,%u,%u,%u\n",
                      idx, test, layer, x, y, got[0], got[1], got[2], got[3], exp[0], exp[1], exp[2], exp[3]);
            mismatch++;
         }
      }
      t->rb->lpVtbl->Unmap(t->rb, 0, NULL);
   }
   printf(D12P_MESH_TAG " a%u test=%s stage=read layer=%u read_hr=0x%08lx judged=%u mismatch=%u\n", idx, test, layer,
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

/* ---- 一次 DispatchMesh 的子测试 --------------------------------------------
 * 空根签名、一层 64×64 目标、清屏后 DispatchMesh 一次、拷出、比对。 */

typedef struct D12P_MESH_DRAW {
   const char *test;
   const char *as;  /* 放大着色器名，空 = 不带放大段 */
   const char *ms;  /* 网格着色器名 */
   const char *ps;  /* 像素着色器名，空 = 不带像素段 */
   UINT gx, gy, gz; /* DispatchMesh 的三个组数 */
   D12P_DRAW_WANT want;
} D12P_MESH_DRAW;

static void
d12p_mesh_draw_run(unsigned idx, ID3D12Device *dev, const D12P_MESH_DRAW *m)
{
   const struct d12p_pso_dxil *as = m->as != NULL ? d12p_mesh_find(m->as) : NULL;
   const struct d12p_pso_dxil *ms = d12p_mesh_find(m->ms);
   const struct d12p_pso_dxil *ps = m->ps != NULL ? d12p_mesh_find(m->ps) : NULL;
   D12P_X12_TARGET t;
   D12P_MESH_PASS pass;
   D12P_MESH_DESC d;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   const char *stage = "";
   char why[192] = "";
   HRESULT th, ph, rs_hr = E_FAIL, pso_hr = E_FAIL;
   int ok = 1;

   if (!d12p_mesh_ready(idx, m->test))
      return;
   if (!d12p_pso_container_ok(ms) || (m->as != NULL && !d12p_pso_container_ok(as)) ||
       (m->ps != NULL && !d12p_pso_container_ok(ps))) {
      printf(D12P_MESH_TAG " a%u test=%s stage=container hr=0x%08lx\n", idx, m->test, (unsigned long)E_FAIL);
      d12p_test(m->test, 0, "container is not DXBC");
      return;
   }
   th = d12p_x12_target_create(dev, DXGI_FORMAT_R8G8B8A8_UNORM, 1, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                               D12P_X12_VIEW_RTV, 1, &t, &stage);
   ph = d12p_mesh_pass_create(dev, &pass);
   d12p_pso_fill_empty(&ver);
   rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
   if (SUCCEEDED(rs_hr) && rs != NULL) {
      memset(&d, 0, sizeof(d));
      d.as = as;
      d.ms = ms;
      d.ps = ps;
      pso_hr = d12p_mesh_pso_create(dev, rs, &d, &pso);
   }
   printf(D12P_MESH_TAG " a%u test=%s stage=setup shader=%s%s%s%s%s target_hr=0x%08lx pass_hr=0x%08lx rs_hr=0x%08lx "
          "pso_hr=0x%08lx removed=0x%08lx\n",
          idx, m->test, m->as != NULL ? m->as : "", m->as != NULL ? "," : "", m->ms, m->ps != NULL ? "," : "",
          m->ps != NULL ? m->ps : "", (unsigned long)th, (unsigned long)ph, (unsigned long)rs_hr,
          (unsigned long)pso_hr, (unsigned long)dev->lpVtbl->GetDeviceRemovedReason(dev));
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

      d12p_mesh_begin(cl, &t, rs, pso);
      pass.list6->lpVtbl->DispatchMesh(pass.list6, m->gx, m->gy, m->gz);
      d12p_x12_copy(cl, &t, D3D12_RESOURCE_STATE_RENDER_TARGET);
      ok = d12p_mesh_run(idx, m->test, dev, &pass, why, sizeof(why));
      if (ok)
         ok = d12p_mesh_judge(idx, m->test, &t, 0, m->want, why, sizeof(why));
   }

   d12p_mesh_finish(m->test, ok, ok ? "" : why);
   d12p_mesh_pass_destroy(&pass);
   d12p_x12_target_destroy(&t);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
}

/* ---- 子测试 ---------------------------------------------------------------- */

/* 读三项能力并打印取值；三次查询都成功为通过，取值只记录。 */
static void
d12p_mesh_caps(unsigned idx, ID3D12Device *dev)
{
   char why[160] = "";

   (void)dev;
   if (FAILED(g_mesh_caps.opt7_hr)) {
      snprintf(why, sizeof(why), "OPTIONS7 hr=0x%08lx", (unsigned long)g_mesh_caps.opt7_hr);
      d12p_test("mesh_caps", 0, why);
      return;
   }
   if (!d12p_mesh_ready(idx, "mesh_caps"))
      return;
   printf(D12P_MESH_TAG " a%u test=mesh_caps feature=OPTIONS7 field=MeshShaderTier hr=0x%08lx value=%u\n", idx,
          (unsigned long)g_mesh_caps.opt7_hr, g_mesh_caps.tier);
   printf(D12P_MESH_TAG " a%u test=mesh_caps feature=OPTIONS9 field=MeshShaderPipelineStatsSupported hr=0x%08lx "
          "value=%u\n",
          idx, (unsigned long)g_mesh_caps.opt9_hr, g_mesh_caps.stats);
   printf(D12P_MESH_TAG " a%u test=mesh_caps feature=OPTIONS12 field=MSPrimitivesPipelineStatisticIncludesCulledPrimitives "
          "hr=0x%08lx value=%d\n",
          idx, (unsigned long)g_mesh_caps.opt12_hr, g_mesh_caps.culled);
   if (FAILED(g_mesh_caps.opt9_hr))
      snprintf(why, sizeof(why), "OPTIONS9 hr=0x%08lx", (unsigned long)g_mesh_caps.opt9_hr);
   else if (FAILED(g_mesh_caps.opt12_hr))
      snprintf(why, sizeof(why), "OPTIONS12 hr=0x%08lx", (unsigned long)g_mesh_caps.opt12_hr);
   d12p_test("mesh_caps", why[0] == '\0', why);
}

/* 网格 + 像素，一个组画 x[8,24) y[8,24) 的方块 */
static void
d12p_mesh_ms_tri(unsigned idx, ID3D12Device *dev)
{
   static const D12P_MESH_DRAW m = {
      "ms_tri", NULL, "mesh_tri_ms", "mesh_color_ps", 1, 1, 1, d12p_mesh_want_rects,
   };

   d12p_mesh_rects_clear();
   d12p_mesh_rects_add(8, 8, 24, 24, d12p_mesh_green);
   d12p_mesh_draw_run(idx, dev, &m);
}

/* DispatchMesh(4,2,3)：24 个组各画一格 */
static void
d12p_mesh_ms_grid(unsigned idx, ID3D12Device *dev)
{
   static const D12P_MESH_DRAW m = {
      "ms_grid", NULL, "mesh_grid_ms", "mesh_color_ps", 4, 2, 3, d12p_mesh_want_rects,
   };

   d12p_mesh_rects_set_cells(d12p_mesh_grid_cells, 24);
   d12p_mesh_draw_run(idx, dev, &m);
}

/* 每图元颜色与 SV_PrimitiveID */
static void
d12p_mesh_ms_perprim(unsigned idx, ID3D12Device *dev)
{
   static const D12P_MESH_DRAW m = {
      "ms_perprim", NULL, "mesh_perprim_ms", "mesh_perprim_ps", 1, 1, 1, d12p_mesh_want_perprim,
   };

   d12p_mesh_draw_run(idx, dev, &m);
}

/* 4 个方块，第 2、4 个经 SV_CullPrimitive 剔除：只有第 1、3 个有颜色，剔除的两块按
 * 清屏色判（不进矩形表）。 */
static void
d12p_mesh_ms_cull(unsigned idx, ID3D12Device *dev)
{
   static const D12P_MESH_DRAW m = {
      "ms_cull", NULL, "mesh_cull_ms", "mesh_color_ps", 1, 1, 1, d12p_mesh_want_rects,
   };

   d12p_mesh_rects_clear();
   d12p_mesh_rects_add(8, 8, 16, 16, d12p_mesh_green);
   d12p_mesh_rects_add(32, 8, 40, 16, d12p_mesh_green);
   d12p_mesh_draw_run(idx, dev, &m);
}

/* 放大 + 网格 + 像素：4 个放大组各派生 2 个网格组，共画 8 格 */
static void
d12p_mesh_as_ms(unsigned idx, ID3D12Device *dev)
{
   static const D12P_MESH_DRAW m = {
      "as_ms", "mesh_payload_as", "mesh_payload_ms", "mesh_color_ps", 2, 2, 1, d12p_mesh_want_rects,
   };

   d12p_mesh_rects_set_cells(d12p_mesh_asms_cells, 8);
   d12p_mesh_draw_run(idx, dev, &m);
}

/* 三个放大组各派生一个网格组，都画同一块；放大组按 (x,y,z) 次序退出光栅化，最后退出的
 * 是组 2（x = 2），方块应为它的颜色 (40,40,200)。 */
static void
d12p_mesh_as_order(unsigned idx, ID3D12Device *dev)
{
   static const D12P_MESH_DRAW m = {
      "as_order", "mesh_order_as", "mesh_order_ms", "mesh_color_ps", 3, 1, 1, d12p_mesh_want_rects,
   };

   d12p_mesh_rects_clear();
   d12p_mesh_rects_add(8, 8, 56, 56, d12p_mesh_order_colors[2]);
   d12p_mesh_draw_run(idx, dev, &m);
}

/* 只含 DISPATCH_MESH 的签名（步长 12）录两遍，各读回一张目标：
 *   第一遍三条命令各 (1,1,1)，网格段每次都画第 0 格（ms_tri 的形状移到 (0,0)）；
 *   第二遍三条命令各 (4,2,3)，计数缓冲给 2、MaxCommandCount 为 3，只有前两条执行，
 *   网格段用 ms_grid 的那一份，画满 24 格。 */
static void
d12p_mesh_ei_mesh(unsigned idx, ID3D12Device *dev)
{
   static const D12P_MESH_CELL cell0 = { 0, { 40, 200, 70, 255 } };
   const struct d12p_pso_dxil *ms0 = d12p_mesh_find("mesh_cell0_ms");
   const struct d12p_pso_dxil *msg = d12p_mesh_find("mesh_grid_ms");
   const struct d12p_pso_dxil *ps = d12p_mesh_find("mesh_color_ps");
   D3D12_DISPATCH_MESH_ARGUMENTS args[3];
   D12P_X12_TARGET t[2];
   D12P_MESH_PASS pass;
   D12P_MESH_DESC d;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   D3D12_INDIRECT_ARGUMENT_DESC item;
   ID3D12Resource *args_buf = NULL, *args2_buf = NULL, *count_buf = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso0 = NULL, *psog = NULL;
   ID3D12CommandSignature *sig = NULL;
   const char *stage = "";
   char why[192] = "";
   const unsigned count = 2u;
   HRESULT th[2] = { E_FAIL, E_FAIL }, ph, rs_hr = E_FAIL, pso0_hr = E_FAIL, psog_hr = E_FAIL;
   HRESULT sig_hr = E_FAIL, args_hr = E_FAIL, args2_hr = E_FAIL, count_hr = E_FAIL;
   const int shaders_ok = d12p_pso_container_ok(ms0) && d12p_pso_container_ok(msg) && d12p_pso_container_ok(ps);
   int ok = 1;
   unsigned k;

   if (!d12p_mesh_ready(idx, "ei_mesh"))
      return;
   memset(t, 0, sizeof(t));
   memset(&pass, 0, sizeof(pass));
   memset(args, 0, sizeof(args));
   for (k = 0; k < 3; k++) {
      args[k].ThreadGroupCountX = 1u;
      args[k].ThreadGroupCountY = 1u;
      args[k].ThreadGroupCountZ = 1u;
   }
   th[0] = d12p_x12_target_create(dev, DXGI_FORMAT_R8G8B8A8_UNORM, 1, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                                  D12P_X12_VIEW_RTV, 1, &t[0], &stage);
   th[1] = d12p_x12_target_create(dev, DXGI_FORMAT_R8G8B8A8_UNORM, 1, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                                  D12P_X12_VIEW_RTV, 1, &t[1], &stage);
   ph = d12p_mesh_pass_create(dev, &pass);
   d12p_pso_fill_empty(&ver);
   rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
   if (SUCCEEDED(rs_hr) && rs != NULL) {
      memset(&d, 0, sizeof(d));
      d.ms = ms0;
      d.ps = ps;
      pso0_hr = d12p_mesh_pso_create(dev, rs, &d, &pso0);
      d.ms = msg;
      psog_hr = d12p_mesh_pso_create(dev, rs, &d, &psog);
   }
   d12p_mesh_item(&item, D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH_MESH);
   if (SUCCEEDED(pso0_hr) && SUCCEEDED(psog_hr)) {
      sig_hr = d12p_mesh_signature(dev, &item, 1, 12, NULL, &sig);
      if (SUCCEEDED(sig_hr)) {
         args_hr = d12p_draw_upload(dev, args, sizeof(args), &args_buf);
         for (k = 0; k < 3; k++) {
            args[k].ThreadGroupCountX = 4u;
            args[k].ThreadGroupCountY = 2u;
            args[k].ThreadGroupCountZ = 3u;
         }
         args2_hr = d12p_draw_upload(dev, args, sizeof(args), &args2_buf);
         count_hr = d12p_draw_upload(dev, &count, sizeof(count), &count_buf);
      }
   }

   printf(D12P_MESH_TAG " a%u test=ei_mesh stage=setup target_hr=0x%08lx,0x%08lx pass_hr=0x%08lx "
          "rs_hr=0x%08lx pso_hr=0x%08lx,0x%08lx sig_hr=0x%08lx args_hr=0x%08lx,0x%08lx "
          "count_hr=0x%08lx stride=12 commands=3 max=3 count=2 row_pitch=%u\n",
          idx, (unsigned long)th[0], (unsigned long)th[1], (unsigned long)ph, (unsigned long)rs_hr,
          (unsigned long)pso0_hr, (unsigned long)psog_hr, (unsigned long)sig_hr, (unsigned long)args_hr,
          (unsigned long)args2_hr, (unsigned long)count_hr, t[0].fp[0].Footprint.RowPitch);

   if (FAILED(th[0]))
      snprintf(why, sizeof(why), "reason=target index=0 stage=%s hr=0x%08lx", stage, (unsigned long)th[0]);
   else if (FAILED(th[1]))
      snprintf(why, sizeof(why), "reason=target index=1 stage=%s hr=0x%08lx", stage, (unsigned long)th[1]);
   else if (FAILED(ph))
      snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)ph);
   else if (!shaders_ok)
      snprintf(why, sizeof(why), "reason=shader shader=mesh_cell0_ms,mesh_grid_ms,mesh_color_ps container missing");
   else if (FAILED(rs_hr))
      snprintf(why, sizeof(why), "reason=rs stage=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
   else if (FAILED(pso0_hr) || FAILED(psog_hr))
      snprintf(why, sizeof(why), "reason=pso hr=0x%08lx,0x%08lx", (unsigned long)pso0_hr,
               (unsigned long)psog_hr);
   else if (FAILED(sig_hr))
      snprintf(why, sizeof(why), "reason=signature hr=0x%08lx", (unsigned long)sig_hr);
   else if (FAILED(args_hr) || FAILED(args2_hr))
      snprintf(why, sizeof(why), "reason=args hr=0x%08lx,0x%08lx", (unsigned long)args_hr,
               (unsigned long)args2_hr);
   else if (FAILED(count_hr))
      snprintf(why, sizeof(why), "reason=count hr=0x%08lx", (unsigned long)count_hr);
   ok = (why[0] == '\0');
   if (ok) {
      ID3D12GraphicsCommandList *cl = pass.base.list;

      d12p_mesh_begin(cl, &t[0], rs, pso0);
      cl->lpVtbl->ExecuteIndirect(cl, sig, 3, args_buf, 0, NULL, 0);
      d12p_x12_copy(cl, &t[0], D3D12_RESOURCE_STATE_RENDER_TARGET);
      d12p_mesh_begin(cl, &t[1], rs, psog);
      cl->lpVtbl->ExecuteIndirect(cl, sig, 3, args2_buf, 0, count_buf, 0);
      d12p_x12_copy(cl, &t[1], D3D12_RESOURCE_STATE_RENDER_TARGET);
      ok = d12p_mesh_run(idx, "ei_mesh", dev, &pass, why, sizeof(why));
      if (ok) {
         d12p_mesh_rects_clear();
         d12p_mesh_rects_add(0, 0, 16, 16, cell0.rgba);
         ok = d12p_mesh_judge(idx, "ei_mesh", &t[0], 0, d12p_mesh_want_rects, why, sizeof(why));
      }
      if (ok) {
         d12p_mesh_rects_set_cells(d12p_mesh_grid_cells, 24);
         ok = d12p_mesh_judge(idx, "ei_mesh", &t[1], 0, d12p_mesh_want_rects, why, sizeof(why));
      }
   } else {
      printf(D12P_MESH_TAG " a%u test=ei_mesh stage=abort %s\n", idx, why);
   }

   d12p_mesh_finish("ei_mesh", ok, ok ? "" : why);
   if (count_buf != NULL)
      count_buf->lpVtbl->Release(count_buf);
   if (args2_buf != NULL)
      args2_buf->lpVtbl->Release(args2_buf);
   if (args_buf != NULL)
      args_buf->lpVtbl->Release(args_buf);
   if (sig != NULL)
      sig->lpVtbl->Release(sig);
   if (psog != NULL)
      psog->lpVtbl->Release(psog);
   if (pso0 != NULL)
      pso0->lpVtbl->Release(pso0);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   d12p_mesh_pass_destroy(&pass);
   d12p_x12_target_destroy(&t[1]);
   d12p_x12_target_destroy(&t[0]);
}

/* 签名是"根常量 + DISPATCH_MESH"（步长 16）：两条命令的根常量是格号 0、1，网格段按根
 * 常量画那一格，颜色按格号（与 ms_grid 的配色相同）。 */
static void
d12p_mesh_ei_mesh_root(unsigned idx, ID3D12Device *dev)
{
   static const D12P_MESH_ROOT_CMD cmds[2] = {
      { 0u, { 1u, 1u, 1u } },
      { 1u, { 1u, 1u, 1u } },
   };
   const struct d12p_pso_dxil *ms = d12p_mesh_find("mesh_root_ms");
   const struct d12p_pso_dxil *ps = d12p_mesh_find("mesh_color_ps");
   D12P_X12_TARGET t;
   D12P_MESH_PASS pass;
   D12P_MESH_DESC d;
   D3D12_INDIRECT_ARGUMENT_DESC items[2];
   ID3D12Resource *args_buf = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   ID3D12CommandSignature *sig = NULL;
   const char *stage = "";
   char why[192] = "";
   HRESULT th, ph, rs_hr = E_FAIL, pso_hr = E_FAIL, sig_hr = E_FAIL, args_hr = E_FAIL;
   const int shaders_ok = d12p_pso_container_ok(ms) && d12p_pso_container_ok(ps);
   int ok = 1;

   if (!d12p_mesh_ready(idx, "ei_mesh_root"))
      return;
   memset(&t, 0, sizeof(t));
   memset(&pass, 0, sizeof(pass));
   th = d12p_x12_target_create(dev, DXGI_FORMAT_R8G8B8A8_UNORM, 1, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                               D12P_X12_VIEW_RTV, 1, &t, &stage);
   ph = d12p_mesh_pass_create(dev, &pass);
   rs_hr = d12p_mesh_root_rs(dev, 1, &rs, &stage);
   if (SUCCEEDED(rs_hr) && rs != NULL) {
      memset(&d, 0, sizeof(d));
      d.ms = ms;
      d.ps = ps;
      pso_hr = d12p_mesh_pso_create(dev, rs, &d, &pso);
   }
   d12p_mesh_item_const(&items[0], 0, 0, 1);
   d12p_mesh_item(&items[1], D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH_MESH);
   if (SUCCEEDED(pso_hr) && pso != NULL) {
      sig_hr = d12p_mesh_signature(dev, items, 2, (UINT)sizeof(D12P_MESH_ROOT_CMD), rs, &sig);
      if (SUCCEEDED(sig_hr))
         args_hr = d12p_draw_upload(dev, cmds, sizeof(cmds), &args_buf);
   }

   printf(D12P_MESH_TAG " a%u test=ei_mesh_root stage=setup target_hr=0x%08lx pass_hr=0x%08lx "
          "rs_hr=0x%08lx pso_hr=0x%08lx sig_hr=0x%08lx args_hr=0x%08lx stride=%u commands=2 "
          "row_pitch=%u\n",
          idx, (unsigned long)th, (unsigned long)ph, (unsigned long)rs_hr, (unsigned long)pso_hr,
          (unsigned long)sig_hr, (unsigned long)args_hr, (unsigned)sizeof(D12P_MESH_ROOT_CMD),
          t.fp[0].Footprint.RowPitch);

   if (FAILED(th))
      snprintf(why, sizeof(why), "reason=target stage=%s hr=0x%08lx", stage, (unsigned long)th);
   else if (FAILED(ph))
      snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)ph);
   else if (!shaders_ok)
      snprintf(why, sizeof(why), "reason=shader shader=mesh_root_ms,mesh_color_ps container missing");
   else if (FAILED(rs_hr))
      snprintf(why, sizeof(why), "reason=rs stage=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
   else if (FAILED(pso_hr))
      snprintf(why, sizeof(why), "reason=pso hr=0x%08lx", (unsigned long)pso_hr);
   else if (FAILED(sig_hr))
      snprintf(why, sizeof(why), "reason=signature hr=0x%08lx", (unsigned long)sig_hr);
   else if (FAILED(args_hr))
      snprintf(why, sizeof(why), "reason=args hr=0x%08lx", (unsigned long)args_hr);
   ok = (why[0] == '\0');
   if (ok) {
      ID3D12GraphicsCommandList *cl = pass.base.list;

      d12p_mesh_begin(cl, &t, rs, pso);
      cl->lpVtbl->ExecuteIndirect(cl, sig, 2, args_buf, 0, NULL, 0);
      d12p_x12_copy(cl, &t, D3D12_RESOURCE_STATE_RENDER_TARGET);
      ok = d12p_mesh_run(idx, "ei_mesh_root", dev, &pass, why, sizeof(why));
      if (ok) {
         d12p_mesh_rects_clear();
         d12p_mesh_rects_add(0, 0, 8, 8, d12p_mesh_grid_cells[0].rgba);
         d12p_mesh_rects_add(8, 0, 16, 8, d12p_mesh_grid_cells[1].rgba);
         ok = d12p_mesh_judge(idx, "ei_mesh_root", &t, 0, d12p_mesh_want_rects, why, sizeof(why));
      }
   } else {
      printf(D12P_MESH_TAG " a%u test=ei_mesh_root stage=abort %s\n", idx, why);
   }

   d12p_mesh_finish("ei_mesh_root", ok, ok ? "" : why);
   if (args_buf != NULL)
      args_buf->lpVtbl->Release(args_buf);
   if (sig != NULL)
      sig->lpVtbl->Release(sig);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   d12p_mesh_pass_destroy(&pass);
   d12p_x12_target_destroy(&t);
}

/* PIPELINE_STATISTICS1 查询包住一次 as_ms（放大组 32 个线程、网格组 4 个线程、每组 2 个
 * 三角）：ASInvocations = 4 组 × 32 = 128、MSInvocations = 8 组 × 4 = 32、MSPrimitives =
 * 8 组 × 2 = 16。OPTIONS9 报不支持时只打印读数（规范说三项为 0），不作判定。 */
static void
d12p_mesh_stats1(unsigned idx, ID3D12Device *dev)
{
   const struct d12p_pso_dxil *as = d12p_mesh_find("mesh_payload_as");
   const struct d12p_pso_dxil *ms = d12p_mesh_find("mesh_payload_ms");
   const struct d12p_pso_dxil *ps = d12p_mesh_find("mesh_color_ps");
   D12P_X12_TARGET t;
   D12P_MESH_PASS pass;
   D12P_MESH_DESC d;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   D3D12_QUERY_HEAP_DESC qd;
   D3D12_QUERY_DATA_PIPELINE_STATISTICS1 st;
   ID3D12QueryHeap *qheap = NULL;
   ID3D12Resource *qrb = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   const char *stage = "";
   char why[192] = "";
   HRESULT th, ph, rs_hr = E_FAIL, pso_hr = E_FAIL, qheap_hr = E_FAIL, qbuf_hr = E_FAIL;
   HRESULT read_hr = E_FAIL;
   const int shaders_ok = d12p_pso_container_ok(as) && d12p_pso_container_ok(ms) && d12p_pso_container_ok(ps);
   int ok = 1;

   if (!d12p_mesh_ready(idx, "stats1"))
      return;
   memset(&t, 0, sizeof(t));
   memset(&pass, 0, sizeof(pass));
   memset(&st, 0, sizeof(st));
   th = d12p_x12_target_create(dev, DXGI_FORMAT_R8G8B8A8_UNORM, 1, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                               D12P_X12_VIEW_RTV, 1, &t, &stage);
   ph = d12p_mesh_pass_create(dev, &pass);
   d12p_pso_fill_empty(&ver);
   rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
   if (SUCCEEDED(rs_hr) && rs != NULL) {
      memset(&d, 0, sizeof(d));
      d.as = as;
      d.ms = ms;
      d.ps = ps;
      pso_hr = d12p_mesh_pso_create(dev, rs, &d, &pso);
   }
   if (SUCCEEDED(pso_hr) && pso != NULL) {
      memset(&qd, 0, sizeof(qd));
      qd.Type = D3D12_QUERY_HEAP_TYPE_PIPELINE_STATISTICS1;
      qd.Count = 1;
      qd.NodeMask = 0;
      qheap_hr = dev->lpVtbl->CreateQueryHeap(dev, &qd, &IID_ID3D12QueryHeap, (void **)&qheap);
      if (SUCCEEDED(qheap_hr) && qheap == NULL)
         qheap_hr = E_FAIL;
      if (SUCCEEDED(qheap_hr)) {
         qbuf_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK,
                                      (UINT64)sizeof(D3D12_QUERY_DATA_PIPELINE_STATISTICS1),
                                      D3D12_RESOURCE_FLAG_NONE, &qrb);
         if (SUCCEEDED(qbuf_hr) && qrb == NULL)
            qbuf_hr = E_FAIL;
      }
   }

   printf(D12P_MESH_TAG " a%u test=stats1 stage=setup target_hr=0x%08lx pass_hr=0x%08lx rs_hr=0x%08lx "
          "pso_hr=0x%08lx qheap_hr=0x%08lx qbuf_hr=0x%08lx supported=%u groups=(2,2,1) row_pitch=%u\n",
          idx, (unsigned long)th, (unsigned long)ph, (unsigned long)rs_hr, (unsigned long)pso_hr,
          (unsigned long)qheap_hr, (unsigned long)qbuf_hr, g_mesh_caps.stats, t.fp[0].Footprint.RowPitch);

   if (FAILED(th))
      snprintf(why, sizeof(why), "reason=target stage=%s hr=0x%08lx", stage, (unsigned long)th);
   else if (FAILED(ph))
      snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)ph);
   else if (!shaders_ok)
      snprintf(why, sizeof(why),
               "reason=shader shader=mesh_payload_as,mesh_payload_ms,mesh_color_ps container missing");
   else if (FAILED(rs_hr))
      snprintf(why, sizeof(why), "reason=rs stage=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
   else if (FAILED(pso_hr))
      snprintf(why, sizeof(why), "reason=pso hr=0x%08lx", (unsigned long)pso_hr);
   else if (FAILED(qheap_hr))
      snprintf(why, sizeof(why), "reason=query_heap hr=0x%08lx", (unsigned long)qheap_hr);
   else if (FAILED(qbuf_hr))
      snprintf(why, sizeof(why), "reason=query_buffer hr=0x%08lx", (unsigned long)qbuf_hr);
   ok = (why[0] == '\0');
   if (ok) {
      ID3D12GraphicsCommandList *cl = pass.base.list;

      d12p_mesh_begin(cl, &t, rs, pso);
      cl->lpVtbl->BeginQuery(cl, qheap, D3D12_QUERY_TYPE_PIPELINE_STATISTICS1, 0);
      pass.list6->lpVtbl->DispatchMesh(pass.list6, 2, 2, 1);
      cl->lpVtbl->EndQuery(cl, qheap, D3D12_QUERY_TYPE_PIPELINE_STATISTICS1, 0);
      cl->lpVtbl->ResolveQueryData(cl, qheap, D3D12_QUERY_TYPE_PIPELINE_STATISTICS1, 0, 1, qrb, 0);
      ok = d12p_mesh_run(idx, "stats1", dev, &pass, why, sizeof(why));
   } else {
      printf(D12P_MESH_TAG " a%u test=stats1 stage=abort %s\n", idx, why);
   }
   if (ok) {
      D3D12_RANGE all;
      void *p = NULL;

      all.Begin = 0;
      all.End = (SIZE_T)sizeof(st);
      read_hr = qrb->lpVtbl->Map(qrb, 0, &all, &p);
      if (SUCCEEDED(read_hr) && p != NULL) {
         memcpy(&st, p, sizeof(st));
         qrb->lpVtbl->Unmap(qrb, 0, NULL);
      } else {
         read_hr = SUCCEEDED(read_hr) ? E_FAIL : read_hr;
         ok = 0;
         snprintf(why, sizeof(why), "query read hr=0x%08lx", (unsigned long)read_hr);
      }
   }
   printf(D12P_MESH_TAG " a%u test=stats1 stage=stats supported=%u read_hr=0x%08lx as_invocations=%llu "
          "ms_invocations=%llu ms_primitives=%llu\n",
          idx, g_mesh_caps.stats, (unsigned long)read_hr, (unsigned long long)st.ASInvocations,
          (unsigned long long)st.MSInvocations, (unsigned long long)st.MSPrimitives);
   if (ok && g_mesh_caps.stats != 0u) {
      if (st.ASInvocations != 128ull) {
         ok = 0;
         snprintf(why, sizeof(why), "as_invocations=%llu want 128", (unsigned long long)st.ASInvocations);
      } else if (st.MSInvocations != 32ull) {
         ok = 0;
         snprintf(why, sizeof(why), "ms_invocations=%llu want 32", (unsigned long long)st.MSInvocations);
      } else if (st.MSPrimitives != 16ull) {
         ok = 0;
         snprintf(why, sizeof(why), "ms_primitives=%llu want 16", (unsigned long long)st.MSPrimitives);
      }
   }

   d12p_mesh_finish("stats1", ok, ok ? "" : why);
   if (qrb != NULL)
      qrb->lpVtbl->Release(qrb);
   if (qheap != NULL)
      qheap->lpVtbl->Release(qheap);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   d12p_mesh_pass_destroy(&pass);
   d12p_x12_target_destroy(&t);
}

/* 视图实例化两个视图、两层渲染目标；网格段按 SV_ViewID 选颜色，第 0 层红、第 1 层蓝。
 * ViewInstancingTier 为 0 时 SKIP reason=view_instancing_tier。 */
static void
d12p_mesh_vi_mesh(unsigned idx, ID3D12Device *dev)
{
   static const D3D12_VIEW_INSTANCE_LOCATION loc[2] = { { 0, 0 }, { 0, 1 } };
   const struct d12p_pso_dxil *ms = d12p_mesh_find("mesh_vi_ms");
   const struct d12p_pso_dxil *ps = d12p_mesh_find("mesh_color_ps");
   D3D12_VIEW_INSTANCING_DESC vi;
   D12P_X12_TARGET t;
   D12P_MESH_PASS pass;
   D12P_MESH_DESC d;
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   const char *stage = "";
   char why[192] = "";
   HRESULT th, ph, rs_hr = E_FAIL, pso_hr = E_FAIL;
   const int shaders_ok = d12p_pso_container_ok(ms) && d12p_pso_container_ok(ps);
   int ok = 1;

   if (!d12p_mesh_ready(idx, "vi_mesh"))
      return;
   if (g_mesh_caps.view_inst_tier == 0u) {
      d12p_test_skip("vi_mesh", idx, "view_instancing_tier");
      return;
   }
   memset(&t, 0, sizeof(t));
   memset(&pass, 0, sizeof(pass));
   memset(&vi, 0, sizeof(vi));
   vi.ViewInstanceCount = 2;
   vi.pViewInstanceLocations = loc;
   vi.Flags = D3D12_VIEW_INSTANCING_FLAG_NONE;
   th = d12p_x12_target_create(dev, DXGI_FORMAT_R8G8B8A8_UNORM, 2, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                               D12P_X12_VIEW_RTV, 1, &t, &stage);
   ph = d12p_mesh_pass_create(dev, &pass);
   d12p_pso_fill_empty(&ver);
   rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
   if (SUCCEEDED(rs_hr) && rs != NULL) {
      memset(&d, 0, sizeof(d));
      d.ms = ms;
      d.ps = ps;
      d.vi = &vi;
      pso_hr = d12p_mesh_pso_create(dev, rs, &d, &pso);
   }

   printf(D12P_MESH_TAG " a%u test=vi_mesh stage=setup target_hr=0x%08lx pass_hr=0x%08lx rs_hr=0x%08lx "
          "pso_hr=0x%08lx views=2 layers=2 locations=0,0;0,1 row_pitch=%u\n",
          idx, (unsigned long)th, (unsigned long)ph, (unsigned long)rs_hr, (unsigned long)pso_hr,
          t.fp[0].Footprint.RowPitch);

   if (FAILED(th))
      snprintf(why, sizeof(why), "reason=target stage=%s hr=0x%08lx", stage, (unsigned long)th);
   else if (FAILED(ph))
      snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)ph);
   else if (!shaders_ok)
      snprintf(why, sizeof(why), "reason=shader shader=mesh_vi_ms,mesh_color_ps container missing");
   else if (FAILED(rs_hr))
      snprintf(why, sizeof(why), "reason=rs stage=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
   else if (FAILED(pso_hr))
      snprintf(why, sizeof(why), "reason=pso hr=0x%08lx", (unsigned long)pso_hr);
   ok = (why[0] == '\0');
   if (ok) {
      ID3D12GraphicsCommandList *cl = pass.base.list;

      d12p_mesh_begin(cl, &t, rs, pso);
      pass.list6->lpVtbl->DispatchMesh(pass.list6, 1, 1, 1);
      d12p_x12_copy(cl, &t, D3D12_RESOURCE_STATE_RENDER_TARGET);
      ok = d12p_mesh_run(idx, "vi_mesh", dev, &pass, why, sizeof(why));
      if (ok) {
         d12p_mesh_rects_clear();
         d12p_mesh_rects_add(8, 8, 56, 56, d12p_mesh_prim0);
         ok = d12p_mesh_judge(idx, "vi_mesh", &t, 0, d12p_mesh_want_rects, why, sizeof(why));
      }
      if (ok) {
         d12p_mesh_rects_clear();
         d12p_mesh_rects_add(8, 8, 56, 56, d12p_mesh_prim1);
         ok = d12p_mesh_judge(idx, "vi_mesh", &t, 1, d12p_mesh_want_rects, why, sizeof(why));
      }
   } else {
      printf(D12P_MESH_TAG " a%u test=vi_mesh stage=abort %s\n", idx, why);
   }

   d12p_mesh_finish("vi_mesh", ok, ok ? "" : why);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   d12p_mesh_pass_destroy(&pass);
   d12p_x12_target_destroy(&t);
}

/* 谓词与 NOT_EQUAL_ZERO：值非 0 的缓冲让画第 0 格的一次网格绘制被跳过，值为 0 的缓冲让
 * 画第 1 格的一次执行。D3D12 的 EQUAL_ZERO 相反（值为 0 时取消命令、非 0 时执行，
 * d3d12probe_pred.h 的 pred_draw 在电脑上按此核对），本项要的是"非 0 跳过、0 执行"，因此
 * 用 NOT_EQUAL_ZERO。谓词缓冲按规范建成默认堆、拷入两个值后转到 PREDICATION 状态
 * （SetPredication 要求缓冲在 PREDICATION 或 INDIRECT_ARGUMENT 状态）；缓冲偏移 0 为
 * 64 位值 1，偏移 512 为 0。两格由同一份网格段经根常量选。 */
static void
d12p_mesh_pred_mesh(unsigned idx, ID3D12Device *dev)
{
   const struct d12p_pso_dxil *ms = d12p_mesh_find("mesh_root_ms");
   const struct d12p_pso_dxil *ps = d12p_mesh_find("mesh_color_ps");
   D12P_X12_TARGET t;
   D12P_MESH_PASS pass;
   D12P_MESH_DESC d;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   ID3D12Resource *pred = NULL, *pred_up = NULL;
   const char *stage = "";
   char why[192] = "";
   unsigned char raw[1024];
   HRESULT th, ph, rs_hr = E_FAIL, pso_hr = E_FAIL, pred_hr[2] = { E_FAIL, E_FAIL };
   const int shaders_ok = d12p_pso_container_ok(ms) && d12p_pso_container_ok(ps);
   int ok = 1;

   if (!d12p_mesh_ready(idx, "pred_mesh"))
      return;
   memset(&t, 0, sizeof(t));
   memset(&pass, 0, sizeof(pass));
   th = d12p_x12_target_create(dev, DXGI_FORMAT_R8G8B8A8_UNORM, 1, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
                               D12P_X12_VIEW_RTV, 1, &t, &stage);
   ph = d12p_mesh_pass_create(dev, &pass);
   rs_hr = d12p_mesh_root_rs(dev, 1, &rs, &stage);
   if (SUCCEEDED(rs_hr) && rs != NULL) {
      memset(&d, 0, sizeof(d));
      d.ms = ms;
      d.ps = ps;
      pso_hr = d12p_mesh_pso_create(dev, rs, &d, &pso);
   }
   if (SUCCEEDED(pso_hr) && pso != NULL) {
      pred_hr[0] = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, (UINT64)sizeof(raw),
                                      D3D12_RESOURCE_FLAG_NONE, &pred);
      memset(raw, 0, sizeof(raw));
      ((UINT *)raw)[0] = 1u;
      pred_hr[1] = d12p_draw_upload(dev, raw, sizeof(raw), &pred_up);
      if (SUCCEEDED(pred_hr[0]) && pred == NULL)
         pred_hr[0] = E_FAIL;
      if (SUCCEEDED(pred_hr[1]) && pred_up == NULL)
         pred_hr[1] = E_FAIL;
   }

   printf(D12P_MESH_TAG " a%u test=pred_mesh stage=setup target_hr=0x%08lx pass_hr=0x%08lx "
          "rs_hr=0x%08lx pso_hr=0x%08lx pred_hr=0x%08lx,0x%08lx values=1@0,0@512 op=not_equal_zero "
          "row_pitch=%u\n",
          idx, (unsigned long)th, (unsigned long)ph, (unsigned long)rs_hr, (unsigned long)pso_hr,
          (unsigned long)pred_hr[0], (unsigned long)pred_hr[1], t.fp[0].Footprint.RowPitch);

   if (FAILED(th))
      snprintf(why, sizeof(why), "reason=target stage=%s hr=0x%08lx", stage, (unsigned long)th);
   else if (FAILED(ph))
      snprintf(why, sizeof(why), "reason=pass hr=0x%08lx", (unsigned long)ph);
   else if (!shaders_ok)
      snprintf(why, sizeof(why), "reason=shader shader=mesh_root_ms,mesh_color_ps container missing");
   else if (FAILED(rs_hr))
      snprintf(why, sizeof(why), "reason=rs stage=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
   else if (FAILED(pso_hr))
      snprintf(why, sizeof(why), "reason=pso hr=0x%08lx", (unsigned long)pso_hr);
   else if (FAILED(pred_hr[0]) || FAILED(pred_hr[1]))
      snprintf(why, sizeof(why), "reason=predicate_buffer hr=0x%08lx,0x%08lx", (unsigned long)pred_hr[0],
               (unsigned long)pred_hr[1]);
   ok = (why[0] == '\0');
   if (ok) {
      ID3D12GraphicsCommandList *cl = pass.base.list;

      d12p_compute_transition(cl, pred, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
      cl->lpVtbl->CopyBufferRegion(cl, pred, 0, pred_up, 0, (UINT64)sizeof(raw));
      d12p_compute_transition(cl, pred, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PREDICATION);
      d12p_mesh_begin(cl, &t, rs, pso);
      /* 第 0 格：谓词值非 0 与 NOT_EQUAL_ZERO，这次网格绘制被跳过 */
      cl->lpVtbl->SetGraphicsRoot32BitConstant(cl, 0, 0u, 0);
      cl->lpVtbl->SetPredication(cl, pred, 0, D3D12_PREDICATION_OP_NOT_EQUAL_ZERO);
      pass.list6->lpVtbl->DispatchMesh(pass.list6, 1, 1, 1);
      /* 不带缓冲时运行时只接受 EQUAL_ZERO（调试层消息 734） */
      cl->lpVtbl->SetPredication(cl, NULL, 0, D3D12_PREDICATION_OP_EQUAL_ZERO);
      /* 第 1 格：谓词值为 0 与 NOT_EQUAL_ZERO，这次网格绘制执行 */
      cl->lpVtbl->SetGraphicsRoot32BitConstant(cl, 0, 1u, 0);
      cl->lpVtbl->SetPredication(cl, pred, 512, D3D12_PREDICATION_OP_NOT_EQUAL_ZERO);
      pass.list6->lpVtbl->DispatchMesh(pass.list6, 1, 1, 1);
      cl->lpVtbl->SetPredication(cl, NULL, 0, D3D12_PREDICATION_OP_EQUAL_ZERO);
      d12p_x12_copy(cl, &t, D3D12_RESOURCE_STATE_RENDER_TARGET);
      ok = d12p_mesh_run(idx, "pred_mesh", dev, &pass, why, sizeof(why));
      if (ok) {
         d12p_mesh_rects_clear();
         d12p_mesh_rects_add(8, 0, 16, 8, d12p_mesh_grid_cells[1].rgba);
         ok = d12p_mesh_judge(idx, "pred_mesh", &t, 0, d12p_mesh_want_rects, why, sizeof(why));
      }
   } else {
      printf(D12P_MESH_TAG " a%u test=pred_mesh stage=abort %s\n", idx, why);
   }

   d12p_mesh_finish("pred_mesh", ok, ok ? "" : why);
   if (pred_up != NULL)
      pred_up->lpVtbl->Release(pred_up);
   if (pred != NULL)
      pred->lpVtbl->Release(pred);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   d12p_mesh_pass_destroy(&pass);
   d12p_x12_target_destroy(&t);
}

/* -mesh 的子测试，按运行次序；新增的项追加在末尾 */
static const D12P_SUBTEST d12p_mesh_tests[] = {
   { "mesh_caps", d12p_mesh_caps, NULL },
   { "ms_tri", d12p_mesh_ms_tri, NULL },
   { "ms_grid", d12p_mesh_ms_grid, NULL },
   { "ms_perprim", d12p_mesh_ms_perprim, NULL },
   { "ms_cull", d12p_mesh_ms_cull, NULL },
   { "as_ms", d12p_mesh_as_ms, NULL },
   { "as_order", d12p_mesh_as_order, NULL },
   { "ei_mesh", d12p_mesh_ei_mesh, NULL },
   { "ei_mesh_root", d12p_mesh_ei_mesh_root, NULL },
   { "stats1", d12p_mesh_stats1, NULL },
   { "vi_mesh", d12p_mesh_vi_mesh, NULL },
   { "pred_mesh", d12p_mesh_pred_mesh, NULL },
};
static const D12P_GROUP d12p_mesh_group = {
   d12p_mesh_tests, (unsigned)(sizeof(d12p_mesh_tests) / sizeof(d12p_mesh_tests[0])), d12p_mesh_gate,
};

#endif
