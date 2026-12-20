/* gpu-win/mesa/tests/fl11probe/fl11probe_thrd.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * fl11probe 的 -thrd 子测试（文档号 D11-VAL-PFL）：
 * 文档：D11-VAL-PFL
 *   thrd_caps        查 D3D11_FEATURE_THREADING，打印 DriverConcurrentCreates 与 DriverCommandLists；
 *   thrd_dc_draw     延迟上下文设渲染目标、视口、着色器与顶点缓冲，清成红再画绿三角，结束后立即执行；
 *   thrd_dc_restore  立即上下文绑好渲染目标后执行只清另一目标的列表，两种 RestoreContextState 各一遍；
 *   thrd_dc_inherit  立即上下文绑好渲染目标后执行只画、不设目标的列表，目标内容不变；
 *   thrd_dc_map      动态常量缓冲在列表里 WRITE_DISCARD 两次、另加一次 NO_OVERWRITE，画两次并读回缓冲；
 *   thrd_dc_update_box 延迟上下文对默认纹理 UpdateSubresource 带目的框；驱动不支持列表时记 SKIP；
 *   thrd_dc_nested   延迟上下文 A 录一条清除，B 执行 a 后再画，立即上下文执行 b；
 *   thrd_dc_query    列表里 Begin/End 遮挡查询包住一次绘制，执行后 GetData 得到像素数；
 *   thrd_dc_reuse    同一延迟上下文录 100 个清除列表逐个执行，再把一个列表执行 3 次；
 *   thrd_dc_threads  4 个线程各录 50 个画小方块的列表，主线程按次序执行，读回整图；
 *   thrd_create_mt   8 个线程各建 200 组常量缓冲、视图与采样器并释放，同时主线程画 200 帧；
 *   thrd_destroy_mt  主线程绘制时另一个线程释放已解绑的纹理，之后 Flush 并读回。
 *
 * 每项都在被测设备与 WARP 参照设备上各运行一遍，全部离屏，不建窗口、不交帧。判据以 CPU 期望图
 * 为准，再与参照侧比一遍：只比两侧时"两边都没写"会被误判为通过。读回都是 64×64 R8G8B8A8_UNORM
 * 渲染目标经同形状的 STAGING 纹理。
 *
 * 本文件由 fl11probe.c 在框架的公共函数之后包含，直接使用框架的判据行、设备创建、编译、读回与
 * 比对函数。延迟上下文由各侧自己的设备建：并发创建能力为 0 时运行时在软件里模拟延迟上下文与
 * 命令列表；能力为真时走驱动的表，探针两边都不改。
 *
 * 设备级错误（设备移除）不吞掉：读取设备移除原因，按子测试的判据记 FAIL 或 SKIP。
 */
#ifndef FL11PROBE_THRD_H
#define FL11PROBE_THRD_H

/* 子测试的一侧结果：运行完、环境不支持、负载或读回失败。 */
enum {
   THRD_RUN_OK = 1,
   THRD_RUN_UNSUPPORTED = 0,
   THRD_RUN_FAILED = -1,
};

#define THRD_W 64u
#define THRD_H 64u

/* thrd_create_mt：8 个线程各建 200 组对象，主线程同时画 200 帧。 */
#define THRD_MT_THREADS 8
#define THRD_MT_ITERS 200
#define THRD_MT_FRAMES 200

/* thrd_dc_threads：4 个线程各录 50 个列表，一张 64×64 图按 16×16 格放 200 个 4×4 方块。 */
#define THRD_DC_THREADS 4
#define THRD_DC_LISTS 50
#define THRD_DC_CELL 4u
#define THRD_DC_GRID 16u

/* 顶点格式：位置 + 颜色，与输入布局的两项对应。 */
typedef struct {
   float x, y, z, w;
   float r, g, b, a;
} thrd_vtx;

/* 一块渲染目标与它的视图。 */
typedef struct {
   ID3D11Texture2D *tex;
   ID3D11RenderTargetView *rtv;
} thrd_rt;

/* 一项子测试用到的着色器、输入布局与光栅状态。缺省光栅状态按背面剔除，全屏三角的绕序会被剔掉，
 * 因此统一绑 CULL_NONE（与 smoke_draw 同一做法）。 */
typedef struct {
   ID3D11VertexShader *vs;
   ID3D11PixelShader *ps;
   ID3D11InputLayout *layout;
   ID3D11RasterizerState *rs;
} thrd_gfx;

/* 四份字节码：顶点着色器一份，三个像素着色器（顶点色、常量缓冲、纹理采样）。 */
typedef struct {
   ID3DBlob *vs;
   ID3DBlob *ps_solid;
   ID3DBlob *ps_cb;
   ID3DBlob *ps_tex;
} thrd_blobs;

/* 被测设备与参照设备的 DriverCommandLists 取值（-1 表示查询失败）。thrd_dc_update_box 按它们决定
 * 是否 SKIP、以及是否与参照侧比对：不支持命令列表的一侧由运行时模拟，带目的框的 UpdateSubresource
 * 有已知问题。 */
static int g_thrd_dut_cmdlists = -1;
static int g_thrd_ref_cmdlists = -1;

/* ---- 建资源与着色器 -------------------------------------------------------------------------------- */

static void
thrd_rt_free(thrd_rt *r)
{
   if (r->rtv) {
      r->rtv->lpVtbl->Release(r->rtv);
      r->rtv = NULL;
   }
   if (r->tex) {
      r->tex->lpVtbl->Release(r->tex);
      r->tex = NULL;
   }
}

/* 64×64 一类的单采样 R8G8B8A8_UNORM 渲染目标。 */
static int
thrd_mk_rt(pdev_t *d, unsigned w, unsigned h, thrd_rt *r, HRESULT *hr)
{
   D3D11_TEXTURE2D_DESC td;
   memset(r, 0, sizeof(*r));
   memset(&td, 0, sizeof(td));
   td.Width = w;
   td.Height = h;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = D3D11_BIND_RENDER_TARGET;
   *hr = d->dev->lpVtbl->CreateTexture2D(d->dev, &td, NULL, &r->tex);
   if (FAILED(*hr) || !r->tex) {
      return 0;
   }
   *hr = d->dev->lpVtbl->CreateRenderTargetView(d->dev, (ID3D11Resource *)r->tex, NULL, &r->rtv);
   if (FAILED(*hr) || !r->rtv) {
      thrd_rt_free(r);
      return 0;
   }
   return 1;
}

/* 不带绑定标志的默认纹理：只用于 UpdateSubresource 的读写。 */
static ID3D11Texture2D *
thrd_mk_plain(pdev_t *d, unsigned w, unsigned h, HRESULT *hr)
{
   D3D11_TEXTURE2D_DESC td;
   ID3D11Texture2D *tex = NULL;
   memset(&td, 0, sizeof(td));
   td.Width = w;
   td.Height = h;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   *hr = d->dev->lpVtbl->CreateTexture2D(d->dev, &td, NULL, &tex);
   return SUCCEEDED(*hr) ? tex : NULL;
}

static ID3D11Buffer *
thrd_mk_vb(ID3D11Device *dev, const thrd_vtx *v, unsigned n, HRESULT *hr)
{
   D3D11_BUFFER_DESC bd;
   D3D11_SUBRESOURCE_DATA sd;
   ID3D11Buffer *buf = NULL;
   memset(&bd, 0, sizeof(bd));
   bd.ByteWidth = n * (unsigned)sizeof(thrd_vtx);
   bd.Usage = D3D11_USAGE_IMMUTABLE;
   bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
   memset(&sd, 0, sizeof(sd));
   sd.pSysMem = v;
   *hr = dev->lpVtbl->CreateBuffer(dev, &bd, &sd, &buf);
   return SUCCEEDED(*hr) ? buf : NULL;
}

static ID3D11VertexShader *
thrd_mk_vs(ID3D11Device *dev, ID3DBlob *blob, HRESULT *hr)
{
   ID3D11VertexShader *sh = NULL;
   *hr = dev->lpVtbl->CreateVertexShader(dev, blob->lpVtbl->GetBufferPointer(blob), blob->lpVtbl->GetBufferSize(blob),
                                         NULL, &sh);
   return SUCCEEDED(*hr) ? sh : NULL;
}

static ID3D11PixelShader *
thrd_mk_ps(ID3D11Device *dev, ID3DBlob *blob, HRESULT *hr)
{
   ID3D11PixelShader *sh = NULL;
   *hr = dev->lpVtbl->CreatePixelShader(dev, blob->lpVtbl->GetBufferPointer(blob), blob->lpVtbl->GetBufferSize(blob),
                                        NULL, &sh);
   return SUCCEEDED(*hr) ? sh : NULL;
}

static thrd_gfx
thrd_gfx_mk(pdev_t *d, ID3DBlob *vsb, ID3DBlob *psb, HRESULT *hr)
{
   static const D3D11_INPUT_ELEMENT_DESC el[2] = {
      { "POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
      { "COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0 },
   };
   D3D11_RASTERIZER_DESC rd;
   thrd_gfx g;
   memset(&g, 0, sizeof(g));
   g.vs = thrd_mk_vs(d->dev, vsb, hr);
   if (!g.vs) {
      return g;
   }
   g.ps = thrd_mk_ps(d->dev, psb, hr);
   if (!g.ps) {
      return g;
   }
   *hr = d->dev->lpVtbl->CreateInputLayout(d->dev, el, 2, vsb->lpVtbl->GetBufferPointer(vsb),
                                           vsb->lpVtbl->GetBufferSize(vsb), &g.layout);
   if (FAILED(*hr) || !g.layout) {
      return g;
   }
   memset(&rd, 0, sizeof(rd));
   rd.FillMode = D3D11_FILL_SOLID;
   rd.CullMode = D3D11_CULL_NONE;
   rd.DepthClipEnable = TRUE;
   *hr = d->dev->lpVtbl->CreateRasterizerState(d->dev, &rd, &g.rs);
   return g;
}

static void
thrd_gfx_free(thrd_gfx *g)
{
   if (g->rs) {
      g->rs->lpVtbl->Release(g->rs);
      g->rs = NULL;
   }
   if (g->layout) {
      g->layout->lpVtbl->Release(g->layout);
      g->layout = NULL;
   }
   if (g->ps) {
      g->ps->lpVtbl->Release(g->ps);
      g->ps = NULL;
   }
   if (g->vs) {
      g->vs->lpVtbl->Release(g->vs);
      g->vs = NULL;
   }
}

/* 四份字节码。任一份编不出时释放已编出的并回 0：调用方把用得到着色器的各项都记 SKIP。 */
static int
thrd_blobs_load(thrd_blobs *b)
{
   memset(b, 0, sizeof(*b));
   b->vs = compile_hlsl("struct VSOut { float4 pos : SV_Position; float4 col : COLOR0; };\n"
                        "VSOut thrd_vs(float4 p : POSITION, float4 c : COLOR0) {\n"
                        "  VSOut o; o.pos = p; o.col = c; return o;\n"
                        "}\n",
                        "thrd_vs", "vs_4_0");
   b->ps_solid = compile_hlsl("struct VSOut { float4 pos : SV_Position; float4 col : COLOR0; };\n"
                              "float4 thrd_ps_solid(VSOut i) : SV_Target { return i.col; }\n",
                              "thrd_ps_solid", "ps_4_0");
   b->ps_cb = compile_hlsl("cbuffer ThrdCB : register(b0) { float4 g_tint; float4 g_pad; };\n"
                           "struct VSOut { float4 pos : SV_Position; float4 col : COLOR0; };\n"
                           "float4 thrd_ps_cb(VSOut i) : SV_Target { return g_tint; }\n",
                           "thrd_ps_cb", "ps_4_0");
   b->ps_tex = compile_hlsl("Texture2D thrd_tex : register(t0);\n"
                            "SamplerState thrd_samp : register(s0);\n"
                            "struct VSOut { float4 pos : SV_Position; float4 col : COLOR0; };\n"
                            "float4 thrd_ps_tex(VSOut i) : SV_Target { return thrd_tex.Sample(thrd_samp, float2(0.5, 0.5)); }\n",
                            "thrd_ps_tex", "ps_4_0");
   if (!b->vs || !b->ps_solid || !b->ps_cb || !b->ps_tex) {
      if (b->vs) {
         b->vs->lpVtbl->Release(b->vs);
      }
      if (b->ps_solid) {
         b->ps_solid->lpVtbl->Release(b->ps_solid);
      }
      if (b->ps_cb) {
         b->ps_cb->lpVtbl->Release(b->ps_cb);
      }
      if (b->ps_tex) {
         b->ps_tex->lpVtbl->Release(b->ps_tex);
      }
      memset(b, 0, sizeof(*b));
      return 0;
   }
   return 1;
}

/* ---- 图与比对 -------------------------------------------------------------------------------------- */

/* 整个渲染目标填一种颜色；颜色分量是 8 位码。 */
static void
thrd_fill_image(uint8_t *img, unsigned w, unsigned h, unsigned r, unsigned g, unsigned b, unsigned a)
{
   for (unsigned i = 0; i < w * h; i++) {
      img[(size_t)i * 4u + 0u] = (uint8_t)r;
      img[(size_t)i * 4u + 1u] = (uint8_t)g;
      img[(size_t)i * 4u + 2u] = (uint8_t)b;
      img[(size_t)i * 4u + 3u] = (uint8_t)a;
   }
}

/* 读回图与紧凑期望图（w*h*4 字节，行主序）逐字节比；mismatch 时写出像素与通道。 */
static int
thrd_cmp_image(const rb_t *a, const uint8_t *exp, unsigned w, unsigned h, const char *what, char *det, size_t detsz)
{
   for (unsigned y = 0; y < h; y++) {
      cmp_t r;
      cmp_bytes(a->data + (SIZE_T)y * a->row_pitch, exp + (SIZE_T)y * w * 4u, (SIZE_T)w * 4u, &r);
      if (!r.ok) {
         const unsigned px = (unsigned)(r.pos / 4u);
         snprintf(det, detsz, "%s pixel (%u,%u) channel %u: got %u want %u", what, px % w, y, (unsigned)(r.pos % 4u),
                  r.got, r.want);
         return 0;
      }
   }
   return 1;
}

/* 两侧的读回图逐字节比，颜色换算的尾数差允许 1 级。 */
static int
thrd_cmp_pair(const rb_t *a, const rb_t *b, unsigned w, unsigned h, char *det, size_t detsz)
{
   cmp_t r;
   cmp_tex_rows(a->data, a->row_pitch, b->data, b->row_pitch, w, h, 1, &r);
   if (!r.ok) {
      snprintf(det, detsz, "dut vs ref byte %zu: got %u want %u", r.pos, r.got, r.want);
      return 0;
   }
   return 1;
}

/* 全屏三角形，三条边的像素中心都在内部，绘制结果整幅都是顶点色。 */
static void
thrd_full_quad(thrd_vtx v[3], float r, float g, float b)
{
   v[0].x = -1.0f;
   v[0].y = -1.0f;
   v[1].x = 3.0f;
   v[1].y = -1.0f;
   v[2].x = -1.0f;
   v[2].y = 3.0f;
   for (int i = 0; i < 3; i++) {
      v[i].z = 0.0f;
      v[i].w = 1.0f;
      v[i].r = r;
      v[i].g = g;
      v[i].b = b;
      v[i].a = 1.0f;
   }
}

/* thrd_dc_threads 的格子：第 n 格是 4×4 像素，颜色按线程号。 */
static void
thrd_cell_quad(unsigned n, int thread_id, thrd_vtx v[6])
{
   static const float cols[THRD_DC_THREADS][3] = { { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f },
                                                   { 0.0f, 0.0f, 1.0f }, { 1.0f, 1.0f, 0.0f } };
   const unsigned gx = n % (unsigned)THRD_DC_GRID;
   const unsigned gy = n / (unsigned)THRD_DC_GRID;
   const float x0 = (float)(gx * THRD_DC_CELL) * 2.0f / (float)THRD_W - 1.0f;
   const float x1 = (float)(gx * THRD_DC_CELL + THRD_DC_CELL) * 2.0f / (float)THRD_W - 1.0f;
   const float y0 = 1.0f - (float)(gy * THRD_DC_CELL) * 2.0f / (float)THRD_H;
   const float y1 = 1.0f - (float)(gy * THRD_DC_CELL + THRD_DC_CELL) * 2.0f / (float)THRD_H;
   const float cr = cols[thread_id % THRD_DC_THREADS][0];
   const float cg = cols[thread_id % THRD_DC_THREADS][1];
   const float cb = cols[thread_id % THRD_DC_THREADS][2];
   memset(v, 0, sizeof(thrd_vtx) * 6u);
   v[0].x = x0;
   v[0].y = y0;
   v[1].x = x1;
   v[1].y = y0;
   v[2].x = x1;
   v[2].y = y1;
   v[3].x = x0;
   v[3].y = y0;
   v[4].x = x1;
   v[4].y = y1;
   v[5].x = x0;
   v[5].y = y1;
   for (int i = 0; i < 6; i++) {
      v[i].z = 0.0f;
      v[i].w = 1.0f;
      v[i].r = cr;
      v[i].g = cg;
      v[i].b = cb;
      v[i].a = 1.0f;
   }
}

/* 设备移除原因；不等于 S_OK 时返回而非 S_OK。 */
static HRESULT
thrd_removed(pdev_t *d)
{
   return d->dev->lpVtbl->GetDeviceRemovedReason(d->dev);
}

/* ---- thrd_caps -------------------------------------------------------------------------------------- */

static void
t_thrd_caps(pdev_t *dut, pdev_t *ref)
{
   D3D11_FEATURE_DATA_THREADING a, b;
   char det[160];
   HRESULT dhr, rhr;
   memset(&a, 0, sizeof(a));
   memset(&b, 0, sizeof(b));
   g_step = "thrd_caps query";
   dhr = dut->dev->lpVtbl->CheckFeatureSupport(dut->dev, D3D11_FEATURE_THREADING, &a, (UINT)sizeof(a));
   rhr = ref->dev->lpVtbl->CheckFeatureSupport(ref->dev, D3D11_FEATURE_THREADING, &b, (UINT)sizeof(b));
   printf("    thrd_caps dut DriverConcurrentCreates=%d DriverCommandLists=%d\n", a.DriverConcurrentCreates ? 1 : 0,
          a.DriverCommandLists ? 1 : 0);
   printf("    thrd_caps ref DriverConcurrentCreates=%d DriverCommandLists=%d\n", b.DriverConcurrentCreates ? 1 : 0,
          b.DriverCommandLists ? 1 : 0);
   fflush(stdout);
   if (FAILED(dhr)) {
      snprintf(det, sizeof(det), "dut D3D11_FEATURE_THREADING query failed hr=0x%08lx", (unsigned long)dhr);
      test_skip("thrd_caps", det);
      return;
   }
   if (FAILED(rhr)) {
      printf("    NOTE: thrd_caps ref query failed hr=0x%08lx\n", (unsigned long)rhr);
      fflush(stdout);
   }
   snprintf(det, sizeof(det), "dut DriverConcurrentCreates=%d DriverCommandLists=%d (printed only)",
            a.DriverConcurrentCreates ? 1 : 0, a.DriverCommandLists ? 1 : 0);
   test_pass("thrd_caps", det);
}

/* ---- thrd_dc_draw ----------------------------------------------------------------------------------- */

/* 半幅三角：斜边在 -31/64 处，像素中心的 x+y 都是 1/32 的整数倍，没有中心落在斜边上。
 * 读回图左上（斜边左下侧）是绿三角，其余是红清屏色。 */
#define THRD_TRI_A 0.515625f /* 33/64 */

static void
thrd_tri_expected(uint8_t *img, unsigned w, unsigned h)
{
   for (unsigned y = 0; y < h; y++) {
      for (unsigned x = 0; x < w; x++) {
         uint8_t *p = img + ((size_t)y * w + x) * 4u;
         const int side = (int)x - (int)y;
         if (side <= -16) {
            p[0] = 0;
            p[1] = 255;
            p[2] = 0;
            p[3] = 255;
         } else {
            p[0] = 255;
            p[1] = 0;
            p[2] = 0;
            p[3] = 255;
         }
      }
   }
}

static int
thrd_dc_draw_side(pdev_t *d, const thrd_blobs *bl, rb_t *out, HRESULT *hr, const char **stage)
{
   thrd_rt rt;
   thrd_gfx g;
   thrd_vtx v[3];
   ID3D11Buffer *vb = NULL;
   ID3D11CommandList *list = NULL;
   ID3D11DeviceContext *dc = NULL;
   D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)THRD_W, (float)THRD_H, 0.0f, 1.0f };
   float red[4] = { 1.0f, 0.0f, 0.0f, 1.0f };
   UINT stride = (UINT)sizeof(thrd_vtx), offset = 0;
   int ok = 0;

   memset(&rt, 0, sizeof(rt));
   memset(&g, 0, sizeof(g));
   memset(out, 0, sizeof(*out));
   memset(v, 0, sizeof(v));
   *stage = "create render target";
   if (!thrd_mk_rt(d, THRD_W, THRD_H, &rt, hr)) {
      goto done;
   }
   *stage = "create shaders";
   g = thrd_gfx_mk(d, bl->vs, bl->ps_solid, hr);
   if (!g.vs || !g.ps || !g.layout || !g.rs) {
      goto done;
   }
   *stage = "create vertex buffer";
   v[0].x = -1.0f;
   v[0].y = -1.0f;
   v[0].z = 0.0f;
   v[0].w = 1.0f;
   v[1].x = THRD_TRI_A;
   v[1].y = -1.0f;
   v[1].z = 0.0f;
   v[1].w = 1.0f;
   v[2].x = -1.0f;
   v[2].y = THRD_TRI_A;
   v[2].z = 0.0f;
   v[2].w = 1.0f;
   for (int i = 0; i < 3; i++) {
      v[i].r = 0.0f;
      v[i].g = 1.0f;
      v[i].b = 0.0f;
      v[i].a = 1.0f;
   }
   vb = thrd_mk_vb(d->dev, v, 3, hr);
   if (!vb) {
      goto done;
   }
   *stage = "CreateDeferredContext";
   *hr = d->dev->lpVtbl->CreateDeferredContext(d->dev, 0, &dc);
   if (FAILED(*hr) || !dc) {
      dc = NULL;
      goto done;
   }
   *stage = "record";
   dc->lpVtbl->OMSetRenderTargets(dc, 1, &rt.rtv, NULL);
   dc->lpVtbl->RSSetViewports(dc, 1, &vp);
   dc->lpVtbl->RSSetState(dc, g.rs);
   dc->lpVtbl->IASetInputLayout(dc, g.layout);
   dc->lpVtbl->IASetPrimitiveTopology(dc, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   dc->lpVtbl->IASetVertexBuffers(dc, 0, 1, &vb, &stride, &offset);
   dc->lpVtbl->VSSetShader(dc, g.vs, NULL, 0);
   dc->lpVtbl->PSSetShader(dc, g.ps, NULL, 0);
   dc->lpVtbl->ClearRenderTargetView(dc, rt.rtv, red);
   dc->lpVtbl->Draw(dc, 3, 0);
   *stage = "FinishCommandList";
   *hr = dc->lpVtbl->FinishCommandList(dc, FALSE, &list);
   if (FAILED(*hr) || !list) {
      goto done;
   }
   *stage = "ExecuteCommandList";
   d->ctx->lpVtbl->ExecuteCommandList(d->ctx, list, FALSE);
   *stage = "readback";
   if (!readback_tex2d(d->dev, d->ctx, rt.tex, out, hr)) {
      goto done;
   }
   ok = 1;
done:
   if (list) {
      list->lpVtbl->Release(list);
   }
   if (dc) {
      dc->lpVtbl->Release(dc);
   }
   if (vb) {
      vb->lpVtbl->Release(vb);
   }
   thrd_gfx_free(&g);
   thrd_rt_free(&rt);
   if (!ok) {
      free(out->data);
      memset(out, 0, sizeof(*out));
      return THRD_RUN_FAILED;
   }
   return THRD_RUN_OK;
}

static void
t_thrd_dc_draw(pdev_t *dut, pdev_t *ref, const thrd_blobs *bl)
{
   rb_t a, b;
   HRESULT dhr = S_OK, rhr = S_OK;
   const char *ds = NULL, *rs = NULL;
   static uint8_t exp[THRD_W * THRD_H * 4u];
   char det[240] = "";
   int ok = 1;

   memset(&a, 0, sizeof(a));
   memset(&b, 0, sizeof(b));
   g_step = "thrd_dc_draw dut";
   const int dst = thrd_dc_draw_side(dut, bl, &a, &dhr, &ds);
   g_step = "thrd_dc_draw ref";
   const int rst = thrd_dc_draw_side(ref, bl, &b, &rhr, &rs);
   if (dst != THRD_RUN_OK) {
      snprintf(det, sizeof(det), "dut %s failed hr=0x%08lx", ds ? ds : "?", (unsigned long)dhr);
      test_fail("thrd_dc_draw", det);
      free(a.data);
      free(b.data);
      return;
   }
   g_step = "thrd_dc_draw compare";
   thrd_tri_expected(exp, THRD_W, THRD_H);
   if (!thrd_cmp_image(&a, exp, THRD_W, THRD_H, "dut vs expected", det, sizeof(det))) {
      ok = 0;
   } else if (rst == THRD_RUN_OK && !thrd_cmp_pair(&a, &b, THRD_W, THRD_H, det, sizeof(det))) {
      ok = 0;
   }
   if (rst != THRD_RUN_OK) {
      printf("    NOTE: thrd_dc_draw ref not run: %s hr=0x%08lx\n", rs ? rs : "?", (unsigned long)rhr);
      fflush(stdout);
   }
   if (ok) {
      if (rst == THRD_RUN_OK) {
         test_pass("thrd_dc_draw", "deferred context clear red + green triangle, Finish(FALSE), execute; "
                                   "8192 pixels match expected and reference");
      } else {
         test_pass("thrd_dc_draw", "dut only; 8192 pixels match expected");
      }
   } else {
      test_fail("thrd_dc_draw", det);
   }
   free(a.data);
   free(b.data);
}

/* ---- thrd_dc_restore -------------------------------------------------------------------------------- */

typedef struct {
   int status;
   const char *stage;
   HRESULT hr;
   int n_false;   /* FALSE 执行后 OMGetRenderTargets 得到的个数 */
   int n_true;    /* TRUE 执行后 OMGetRenderTargets 得到的个数 */
   int true_is_a; /* TRUE 执行后返回的视图就是执行前绑的那个 */
   rb_t out_a, out_b;
} thrd_restore_res;

static void
thrd_restore_free(thrd_restore_res *r)
{
   free(r->out_a.data);
   free(r->out_b.data);
   memset(&r->out_a, 0, sizeof(r->out_a));
   memset(&r->out_b, 0, sizeof(r->out_b));
}

static int
thrd_dc_restore_side(pdev_t *d, thrd_restore_res *r)
{
   thrd_rt ra, rb;
   ID3D11CommandList *list = NULL;
   ID3D11DeviceContext *dc = NULL;
   D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)THRD_W, (float)THRD_H, 0.0f, 1.0f };
   float blue[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
   float green[4] = { 0.0f, 1.0f, 0.0f, 1.0f };
   ID3D11RenderTargetView *got = NULL;
   int ok = 0;

   memset(r, 0, sizeof(*r));
   memset(&ra, 0, sizeof(ra));
   memset(&rb, 0, sizeof(rb));
   r->stage = "create render targets";
   if (!thrd_mk_rt(d, THRD_W, THRD_H, &ra, &r->hr) || !thrd_mk_rt(d, THRD_W, THRD_H, &rb, &r->hr)) {
      goto done;
   }
   r->stage = "CreateDeferredContext";
   r->hr = d->dev->lpVtbl->CreateDeferredContext(d->dev, 0, &dc);
   if (FAILED(r->hr) || !dc) {
      dc = NULL;
      goto done;
   }
   /* 立即上下文先设好一个目标与视口，作为 TRUE 时要恢复的原状态。 */
   r->stage = "immediate state";
   d->ctx->lpVtbl->OMSetRenderTargets(d->ctx, 1, &ra.rtv, NULL);
   d->ctx->lpVtbl->RSSetViewports(d->ctx, 1, &vp);
   d->ctx->lpVtbl->ClearRenderTargetView(d->ctx, ra.rtv, blue);

   r->stage = "record clear of B";
   dc->lpVtbl->OMSetRenderTargets(dc, 1, &rb.rtv, NULL);
   dc->lpVtbl->RSSetViewports(dc, 1, &vp);
   dc->lpVtbl->ClearRenderTargetView(dc, rb.rtv, green);
   r->stage = "FinishCommandList";
   r->hr = dc->lpVtbl->FinishCommandList(dc, FALSE, &list);
   if (FAILED(r->hr) || !list) {
      goto done;
   }
   r->stage = "ExecuteCommandList(FALSE)";
   d->ctx->lpVtbl->ExecuteCommandList(d->ctx, list, FALSE);
   d->ctx->lpVtbl->OMGetRenderTargets(d->ctx, 1, &got, NULL);
   r->n_false = got ? 1 : 0;
   if (got) {
      got->lpVtbl->Release(got);
      got = NULL;
   }
   /* 重新绑回原目标，再执行一遍同一列表，这次让运行时保存并恢复状态。 */
   r->stage = "ExecuteCommandList(TRUE)";
   d->ctx->lpVtbl->OMSetRenderTargets(d->ctx, 1, &ra.rtv, NULL);
   d->ctx->lpVtbl->ExecuteCommandList(d->ctx, list, TRUE);
   d->ctx->lpVtbl->OMGetRenderTargets(d->ctx, 1, &got, NULL);
   r->n_true = got ? 1 : 0;
   r->true_is_a = got == ra.rtv;
   if (got) {
      got->lpVtbl->Release(got);
      got = NULL;
   }
   r->stage = "readback A";
   if (!readback_tex2d(d->dev, d->ctx, ra.tex, &r->out_a, &r->hr)) {
      goto done;
   }
   r->stage = "readback B";
   if (!readback_tex2d(d->dev, d->ctx, rb.tex, &r->out_b, &r->hr)) {
      goto done;
   }
   ok = 1;
done:
   if (list) {
      list->lpVtbl->Release(list);
   }
   if (dc) {
      dc->lpVtbl->Release(dc);
   }
   thrd_rt_free(&ra);
   thrd_rt_free(&rb);
   if (!ok) {
      thrd_restore_free(r);
      return THRD_RUN_FAILED;
   }
   return THRD_RUN_OK;
}

static void
t_thrd_dc_restore(pdev_t *dut, pdev_t *ref)
{
   thrd_restore_res a, b;
   static uint8_t exp[THRD_W * THRD_H * 4u];
   char det[280] = "";
   int ok = 1;

   g_step = "thrd_dc_restore dut";
   const int ds = thrd_dc_restore_side(dut, &a);
   g_step = "thrd_dc_restore ref";
   const int rs = thrd_dc_restore_side(ref, &b);
   if (ds != THRD_RUN_OK) {
      snprintf(det, sizeof(det), "dut %s failed hr=0x%08lx", a.stage ? a.stage : "?", (unsigned long)a.hr);
      test_fail("thrd_dc_restore", det);
      thrd_restore_free(&a);
      thrd_restore_free(&b);
      return;
   }
   if (a.n_false != 0) {
      snprintf(det, sizeof(det), "dut RestoreContextState=FALSE left %d render target(s), want 0", a.n_false);
      ok = 0;
   } else if (a.n_true != 1 || !a.true_is_a) {
      snprintf(det, sizeof(det), "dut RestoreContextState=TRUE left %d render target(s), original restored=%d",
               a.n_true, a.true_is_a ? 1 : 0);
      ok = 0;
   } else {
      thrd_fill_image(exp, THRD_W, THRD_H, 0, 0, 255, 255);
      if (!thrd_cmp_image(&a.out_a, exp, THRD_W, THRD_H, "dut A vs expected", det, sizeof(det))) {
         ok = 0;
      } else {
         thrd_fill_image(exp, THRD_W, THRD_H, 0, 255, 0, 255);
         if (!thrd_cmp_image(&a.out_b, exp, THRD_W, THRD_H, "dut B vs expected", det, sizeof(det))) {
            ok = 0;
         } else if (rs == THRD_RUN_OK &&
                    !thrd_cmp_pair(&a.out_a, &b.out_a, THRD_W, THRD_H, det, sizeof(det))) {
            ok = 0;
         }
      }
   }
   if (rs != THRD_RUN_OK) {
      printf("    NOTE: thrd_dc_restore ref not run: %s hr=0x%08lx\n", b.stage ? b.stage : "?", (unsigned long)b.hr);
      fflush(stdout);
   } else if (b.n_false != 0 || (b.n_true != 1 || !b.true_is_a)) {
      printf("    NOTE: thrd_dc_restore ref: FALSE left %d, TRUE left %d restored=%d\n", b.n_false, b.n_true,
             b.true_is_a ? 1 : 0);
      fflush(stdout);
   }
   if (ok) {
      test_pass("thrd_dc_restore", "execute list: state cleared before/after with FALSE, original render target "
                                   "restored with TRUE; A 4096 pixels blue, B green");
   } else {
      test_fail("thrd_dc_restore", det);
   }
   thrd_restore_free(&a);
   thrd_restore_free(&b);
}

/* ---- thrd_dc_inherit -------------------------------------------------------------------------------- */

static int
thrd_dc_inherit_side(pdev_t *d, const thrd_blobs *bl, rb_t *out, HRESULT *hr, const char **stage)
{
   thrd_rt rt;
   thrd_gfx g;
   thrd_vtx v[3];
   ID3D11Buffer *vb = NULL;
   ID3D11CommandList *list = NULL;
   ID3D11DeviceContext *dc = NULL;
   D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)THRD_W, (float)THRD_H, 0.0f, 1.0f };
   float blue[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
   UINT stride = (UINT)sizeof(thrd_vtx), offset = 0;
   int ok = 0;

   memset(&rt, 0, sizeof(rt));
   memset(&g, 0, sizeof(g));
   memset(out, 0, sizeof(*out));
   *stage = "create render target";
   if (!thrd_mk_rt(d, THRD_W, THRD_H, &rt, hr)) {
      goto done;
   }
   *stage = "create shaders";
   g = thrd_gfx_mk(d, bl->vs, bl->ps_solid, hr);
   if (!g.vs || !g.ps || !g.layout || !g.rs) {
      goto done;
   }
   thrd_full_quad(v, 0.0f, 1.0f, 0.0f);
   *stage = "create vertex buffer";
   vb = thrd_mk_vb(d->dev, v, 3, hr);
   if (!vb) {
      goto done;
   }
   /* 立即上下文绑好目标并清成蓝：命令列表不设目标，绘制不该落到它上面。 */
   *stage = "immediate state";
   d->ctx->lpVtbl->OMSetRenderTargets(d->ctx, 1, &rt.rtv, NULL);
   d->ctx->lpVtbl->RSSetViewports(d->ctx, 1, &vp);
   d->ctx->lpVtbl->ClearRenderTargetView(d->ctx, rt.rtv, blue);
   *stage = "CreateDeferredContext";
   *hr = d->dev->lpVtbl->CreateDeferredContext(d->dev, 0, &dc);
   if (FAILED(*hr) || !dc) {
      dc = NULL;
      goto done;
   }
   *stage = "record draw only";
   dc->lpVtbl->IASetInputLayout(dc, g.layout);
   dc->lpVtbl->IASetPrimitiveTopology(dc, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   dc->lpVtbl->IASetVertexBuffers(dc, 0, 1, &vb, &stride, &offset);
   dc->lpVtbl->VSSetShader(dc, g.vs, NULL, 0);
   dc->lpVtbl->PSSetShader(dc, g.ps, NULL, 0);
   dc->lpVtbl->Draw(dc, 3, 0);
   *stage = "FinishCommandList";
   *hr = dc->lpVtbl->FinishCommandList(dc, FALSE, &list);
   if (FAILED(*hr) || !list) {
      goto done;
   }
   *stage = "ExecuteCommandList";
   d->ctx->lpVtbl->ExecuteCommandList(d->ctx, list, TRUE);
   *stage = "readback";
   if (!readback_tex2d(d->dev, d->ctx, rt.tex, out, hr)) {
      goto done;
   }
   ok = 1;
done:
   if (list) {
      list->lpVtbl->Release(list);
   }
   if (dc) {
      dc->lpVtbl->Release(dc);
   }
   if (vb) {
      vb->lpVtbl->Release(vb);
   }
   thrd_gfx_free(&g);
   thrd_rt_free(&rt);
   if (!ok) {
      free(out->data);
      memset(out, 0, sizeof(*out));
      return THRD_RUN_FAILED;
   }
   return THRD_RUN_OK;
}

static void
t_thrd_dc_inherit(pdev_t *dut, pdev_t *ref, const thrd_blobs *bl)
{
   rb_t a, b;
   HRESULT dhr = S_OK, rhr = S_OK;
   const char *ds = NULL, *rs = NULL;
   static uint8_t exp[THRD_W * THRD_H * 4u];
   char det[240] = "";
   int ok = 1;

   memset(&a, 0, sizeof(a));
   memset(&b, 0, sizeof(b));
   g_step = "thrd_dc_inherit dut";
   const int dst = thrd_dc_inherit_side(dut, bl, &a, &dhr, &ds);
   g_step = "thrd_dc_inherit ref";
   const int rst = thrd_dc_inherit_side(ref, bl, &b, &rhr, &rs);
   if (dst != THRD_RUN_OK) {
      snprintf(det, sizeof(det), "dut %s failed hr=0x%08lx", ds ? ds : "?", (unsigned long)dhr);
      test_fail("thrd_dc_inherit", det);
      free(a.data);
      free(b.data);
      return;
   }
   thrd_fill_image(exp, THRD_W, THRD_H, 0, 0, 255, 255);
   if (!thrd_cmp_image(&a, exp, THRD_W, THRD_H, "dut vs expected", det, sizeof(det))) {
      ok = 0;
   } else if (rst == THRD_RUN_OK && !thrd_cmp_pair(&a, &b, THRD_W, THRD_H, det, sizeof(det))) {
      ok = 0;
   }
   if (rst != THRD_RUN_OK) {
      printf("    NOTE: thrd_dc_inherit ref not run: %s hr=0x%08lx\n", rs ? rs : "?", (unsigned long)rhr);
      fflush(stdout);
   }
   if (ok) {
      test_pass("thrd_dc_inherit", "list draws without a render target; immediate target stays blue, "
                                   "4096 pixels unchanged");
   } else {
      test_fail("thrd_dc_inherit", det);
   }
   free(a.data);
   free(b.data);
}

/* ---- thrd_dc_map ------------------------------------------------------------------------------------ */

typedef struct {
   int status;
   const char *stage;
   HRESULT hr;
   int no_overwrite; /* 1 = 追加那段运行过；0 = 设备不支持，运行过但没比 */
   uint32_t words[8]; /* 常量缓冲读回：tint 四个分量 + pad 四个分量 */
   rb_t out_a, out_b;
} thrd_map_res;

static void
thrd_map_free(thrd_map_res *r)
{
   free(r->out_a.data);
   free(r->out_b.data);
   memset(&r->out_a, 0, sizeof(r->out_a));
   memset(&r->out_b, 0, sizeof(r->out_b));
}

static int
thrd_dc_map_side(pdev_t *d, const thrd_blobs *bl, thrd_map_res *r)
{
   thrd_rt ra, rb;
   thrd_gfx g;
   thrd_vtx v[3];
   ID3D11Buffer *vb = NULL, *cb = NULL, *stg = NULL;
   ID3D11CommandList *list = NULL;
   ID3D11DeviceContext *dc = NULL;
   D3D11_BUFFER_DESC bd;
   D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)THRD_W, (float)THRD_H, 0.0f, 1.0f };
   D3D11_FEATURE_DATA_D3D11_OPTIONS opt;
   float black[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
   D3D11_MAPPED_SUBRESOURCE m;
   UINT stride = (UINT)sizeof(thrd_vtx), offset = 0;
   int ok = 0;

   memset(r, 0, sizeof(*r));
   memset(&ra, 0, sizeof(ra));
   memset(&rb, 0, sizeof(rb));
   memset(&g, 0, sizeof(g));
   r->stage = "create render targets";
   if (!thrd_mk_rt(d, THRD_W, THRD_H, &ra, &r->hr) || !thrd_mk_rt(d, THRD_W, THRD_H, &rb, &r->hr)) {
      goto done;
   }
   r->stage = "create shaders";
   g = thrd_gfx_mk(d, bl->vs, bl->ps_cb, &r->hr);
   if (!g.vs || !g.ps || !g.layout || !g.rs) {
      goto done;
   }
   thrd_full_quad(v, 0.0f, 0.0f, 0.0f);
   r->stage = "create vertex buffer";
   vb = thrd_mk_vb(d->dev, v, 3, &r->hr);
   if (!vb) {
      goto done;
   }
   /* 32 字节动态常量缓冲：前 16 字节是 tint，后 16 字节是另一次写入的后半段。 */
   r->stage = "create constant buffer";
   memset(&bd, 0, sizeof(bd));
   bd.ByteWidth = 32;
   bd.Usage = D3D11_USAGE_DYNAMIC;
   bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
   bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
   r->hr = d->dev->lpVtbl->CreateBuffer(d->dev, &bd, NULL, &cb);
   if (FAILED(r->hr) || !cb) {
      goto done;
   }
   r->stage = "CreateDeferredContext";
   r->hr = d->dev->lpVtbl->CreateDeferredContext(d->dev, 0, &dc);
   if (FAILED(r->hr) || !dc) {
      dc = NULL;
      goto done;
   }
   r->stage = "record";
   dc->lpVtbl->IASetInputLayout(dc, g.layout);
   dc->lpVtbl->IASetPrimitiveTopology(dc, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   dc->lpVtbl->IASetVertexBuffers(dc, 0, 1, &vb, &stride, &offset);
   dc->lpVtbl->VSSetShader(dc, g.vs, NULL, 0);
   dc->lpVtbl->PSSetShader(dc, g.ps, NULL, 0);
   dc->lpVtbl->PSSetConstantBuffers(dc, 0, 1, &cb);
   dc->lpVtbl->RSSetViewports(dc, 1, &vp);
   dc->lpVtbl->RSSetState(dc, g.rs);

   /* 第一次 WRITE_DISCARD：绿，后半段 11。 */
   dc->lpVtbl->OMSetRenderTargets(dc, 1, &ra.rtv, NULL);
   dc->lpVtbl->ClearRenderTargetView(dc, ra.rtv, black);
   r->stage = "Map(WRITE_DISCARD) 1";
   r->hr = dc->lpVtbl->Map(dc, (ID3D11Resource *)cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m);
   if (FAILED(r->hr)) {
      goto done;
   }
   {
      float *p = (float *)m.pData;
      p[0] = 0.0f;
      p[1] = 1.0f;
      p[2] = 0.0f;
      p[3] = 1.0f;
      p[4] = 11.0f;
      p[5] = 11.0f;
      p[6] = 11.0f;
      p[7] = 11.0f;
   }
   dc->lpVtbl->Unmap(dc, (ID3D11Resource *)cb, 0);
   dc->lpVtbl->Draw(dc, 3, 0);

   /* 第二次 WRITE_DISCARD：蓝，后半段 22。 */
   dc->lpVtbl->OMSetRenderTargets(dc, 1, &rb.rtv, NULL);
   dc->lpVtbl->ClearRenderTargetView(dc, rb.rtv, black);
   r->stage = "Map(WRITE_DISCARD) 2";
   r->hr = dc->lpVtbl->Map(dc, (ID3D11Resource *)cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m);
   if (FAILED(r->hr)) {
      goto done;
   }
   {
      float *p = (float *)m.pData;
      p[0] = 0.0f;
      p[1] = 0.0f;
      p[2] = 1.0f;
      p[3] = 1.0f;
      p[4] = 22.0f;
      p[5] = 22.0f;
      p[6] = 22.0f;
      p[7] = 22.0f;
   }
   dc->lpVtbl->Unmap(dc, (ID3D11Resource *)cb, 0);
   dc->lpVtbl->Draw(dc, 3, 0);

   /* 追加写入后半段。11.0 的运行时只在能力字段为真时接受动态常量缓冲的 NO_OVERWRITE，
    * 因此先查 D3D11_OPTIONS；不支持时只打 NOTE，不比这一段。 */
   memset(&opt, 0, sizeof(opt));
   r->hr = d->dev->lpVtbl->CheckFeatureSupport(d->dev, D3D11_FEATURE_D3D11_OPTIONS, &opt, (UINT)sizeof(opt));
   if (SUCCEEDED(r->hr) && opt.MapNoOverwriteOnDynamicConstantBuffer) {
      r->stage = "Map(WRITE_NO_OVERWRITE)";
      r->hr = dc->lpVtbl->Map(dc, (ID3D11Resource *)cb, 0, D3D11_MAP_WRITE_NO_OVERWRITE, 0, &m);
      if (FAILED(r->hr)) {
         goto done;
      }
      {
         float *p = (float *)m.pData;
         p[4] = 2.0f;
         p[5] = 2.0f;
         p[6] = 2.0f;
         p[7] = 2.0f;
      }
      dc->lpVtbl->Unmap(dc, (ID3D11Resource *)cb, 0);
      r->no_overwrite = 1;
   }
   r->stage = "FinishCommandList";
   r->hr = dc->lpVtbl->FinishCommandList(dc, FALSE, &list);
   if (FAILED(r->hr) || !list) {
      goto done;
   }
   r->stage = "ExecuteCommandList";
   d->ctx->lpVtbl->ExecuteCommandList(d->ctx, list, FALSE);
   r->stage = "readback render targets";
   if (!readback_tex2d(d->dev, d->ctx, ra.tex, &r->out_a, &r->hr)) {
      goto done;
   }
   if (!readback_tex2d(d->dev, d->ctx, rb.tex, &r->out_b, &r->hr)) {
      goto done;
   }
   /* 动态常量缓冲拷到暂存再读：执行后立即上下文看到的是列表最后一次写入的内容。 */
   r->stage = "readback constant buffer";
   memset(&bd, 0, sizeof(bd));
   bd.ByteWidth = 32;
   bd.Usage = D3D11_USAGE_STAGING;
   bd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
   r->hr = d->dev->lpVtbl->CreateBuffer(d->dev, &bd, NULL, &stg);
   if (FAILED(r->hr) || !stg) {
      goto done;
   }
   d->ctx->lpVtbl->CopyResource(d->ctx, (ID3D11Resource *)stg, (ID3D11Resource *)cb);
   r->hr = d->ctx->lpVtbl->Map(d->ctx, (ID3D11Resource *)stg, 0, D3D11_MAP_READ, 0, &m);
   if (FAILED(r->hr)) {
      goto done;
   }
   memcpy(r->words, m.pData, sizeof(r->words));
   d->ctx->lpVtbl->Unmap(d->ctx, (ID3D11Resource *)stg, 0);
   ok = 1;
done:
   if (stg) {
      stg->lpVtbl->Release(stg);
   }
   if (list) {
      list->lpVtbl->Release(list);
   }
   if (dc) {
      dc->lpVtbl->Release(dc);
   }
   if (cb) {
      cb->lpVtbl->Release(cb);
   }
   if (vb) {
      vb->lpVtbl->Release(vb);
   }
   thrd_gfx_free(&g);
   thrd_rt_free(&ra);
   thrd_rt_free(&rb);
   if (!ok) {
      thrd_map_free(r);
      return THRD_RUN_FAILED;
   }
   return THRD_RUN_OK;
}

/* 读回的字按 float 看待后与期望值比；非有限值直接算不同。 */
static int
thrd_word_is(uint32_t w, float want)
{
   float f;
   memcpy(&f, &w, sizeof(f));
   return f == want;
}

static void
t_thrd_dc_map(pdev_t *dut, pdev_t *ref, const thrd_blobs *bl)
{
   thrd_map_res a, b;
   static uint8_t exp[THRD_W * THRD_H * 4u];
   char det[280] = "";
   int ok = 1;

   g_step = "thrd_dc_map dut";
   const int ds = thrd_dc_map_side(dut, bl, &a);
   g_step = "thrd_dc_map ref";
   const int rs = thrd_dc_map_side(ref, bl, &b);
   if (ds != THRD_RUN_OK) {
      snprintf(det, sizeof(det), "dut %s failed hr=0x%08lx", a.stage ? a.stage : "?", (unsigned long)a.hr);
      test_fail("thrd_dc_map", det);
      thrd_map_free(&a);
      thrd_map_free(&b);
      return;
   }
   thrd_fill_image(exp, THRD_W, THRD_H, 0, 255, 0, 255);
   if (!thrd_cmp_image(&a.out_a, exp, THRD_W, THRD_H, "dut A vs expected", det, sizeof(det))) {
      ok = 0;
   } else {
      thrd_fill_image(exp, THRD_W, THRD_H, 0, 0, 255, 255);
      if (!thrd_cmp_image(&a.out_b, exp, THRD_W, THRD_H, "dut B vs expected", det, sizeof(det))) {
         ok = 0;
      } else if (!(thrd_word_is(a.words[0], 0.0f) && thrd_word_is(a.words[1], 0.0f) &&
                   thrd_word_is(a.words[2], 1.0f) && thrd_word_is(a.words[3], 1.0f))) {
         snprintf(det, sizeof(det), "dut constant buffer tint: got (%.3f,%.3f,%.3f,%.3f) want (0,0,1,1)",
                  *(const float *)&a.words[0], *(const float *)&a.words[1], *(const float *)&a.words[2],
                  *(const float *)&a.words[3]);
         ok = 0;
      } else {
         const float pad_want = a.no_overwrite ? 2.0f : 22.0f;
         if (!(thrd_word_is(a.words[4], pad_want) && thrd_word_is(a.words[5], pad_want) &&
               thrd_word_is(a.words[6], pad_want) && thrd_word_is(a.words[7], pad_want))) {
            snprintf(det, sizeof(det), "dut constant buffer second half: got (%.3f,%.3f,%.3f,%.3f) want %.1f",
                     *(const float *)&a.words[4], *(const float *)&a.words[5], *(const float *)&a.words[6],
                     *(const float *)&a.words[7], pad_want);
            ok = 0;
         } else if (rs == THRD_RUN_OK &&
                    (!thrd_cmp_pair(&a.out_a, &b.out_a, THRD_W, THRD_H, det, sizeof(det)) ||
                     !thrd_cmp_pair(&a.out_b, &b.out_b, THRD_W, THRD_H, det, sizeof(det)))) {
            ok = 0;
         }
      }
   }
   if (!a.no_overwrite) {
      printf("    NOTE: thrd_dc_map dut MapNoOverwriteOnDynamicConstantBuffer=0; the no-overwrite append was not run\n");
      fflush(stdout);
   }
   if (rs != THRD_RUN_OK) {
      printf("    NOTE: thrd_dc_map ref not run: %s hr=0x%08lx\n", b.stage ? b.stage : "?", (unsigned long)b.hr);
      fflush(stdout);
   }
   if (ok) {
      test_pass("thrd_dc_map", a.no_overwrite
                                    ? "two WRITE_DISCARD maps + one NO_OVERWRITE append; A green, B blue, "
                                      "buffer tint (0,0,1,1) and second half 2"
                                    : "two WRITE_DISCARD maps; A green, B blue, buffer tint (0,0,1,1); "
                                      "no-overwrite not supported");
   } else {
      test_fail("thrd_dc_map", det);
   }
   thrd_map_free(&a);
   thrd_map_free(&b);
}

/* ---- thrd_dc_update_box ----------------------------------------------------------------------------- */

typedef struct {
   int status;
   const char *stage;
   HRESULT hr;
   rb_t out;
} thrd_box_res;

#define THRD_BOX_L 8u
#define THRD_BOX_T 4u
#define THRD_BOX_R 40u
#define THRD_BOX_B 20u

static int
thrd_dc_update_box_side(pdev_t *d, thrd_box_res *r)
{
   ID3D11Texture2D *tex = NULL;
   ID3D11CommandList *list = NULL;
   ID3D11DeviceContext *dc = NULL;
   D3D11_BOX box;
   static uint8_t base[THRD_W * THRD_H * 4u];
   static uint8_t patch[(THRD_BOX_R - THRD_BOX_L) * (THRD_BOX_B - THRD_BOX_T) * 4u];
   int ok = 0;

   memset(r, 0, sizeof(*r));
   r->stage = "create texture";
   tex = thrd_mk_plain(d, THRD_W, THRD_H, &r->hr);
   if (!tex) {
      goto done;
   }
   /* 整张先写成一种底色，再在延迟上下文上按目的框改中间一块。 */
   thrd_fill_image(base, THRD_W, THRD_H, 0, 64, 128, 255);
   thrd_fill_image(patch, THRD_BOX_R - THRD_BOX_L, THRD_BOX_B - THRD_BOX_T, 255, 128, 0, 255);
   r->stage = "UpdateSubresource base";
   d->ctx->lpVtbl->UpdateSubresource(d->ctx, (ID3D11Resource *)tex, 0, NULL, base, THRD_W * 4u, 0);
   r->stage = "CreateDeferredContext";
   r->hr = d->dev->lpVtbl->CreateDeferredContext(d->dev, 0, &dc);
   if (FAILED(r->hr) || !dc) {
      dc = NULL;
      goto done;
   }
   r->stage = "UpdateSubresource box";
   box.left = THRD_BOX_L;
   box.top = THRD_BOX_T;
   box.front = 0;
   box.right = THRD_BOX_R;
   box.bottom = THRD_BOX_B;
   box.back = 1;
   dc->lpVtbl->UpdateSubresource(dc, (ID3D11Resource *)tex, 0, &box, patch, (THRD_BOX_R - THRD_BOX_L) * 4u, 0);
   r->stage = "FinishCommandList";
   r->hr = dc->lpVtbl->FinishCommandList(dc, FALSE, &list);
   if (FAILED(r->hr) || !list) {
      goto done;
   }
   r->stage = "ExecuteCommandList";
   d->ctx->lpVtbl->ExecuteCommandList(d->ctx, list, FALSE);
   r->stage = "readback";
   if (!readback_tex2d(d->dev, d->ctx, tex, &r->out, &r->hr)) {
      goto done;
   }
   ok = 1;
done:
   if (list) {
      list->lpVtbl->Release(list);
   }
   if (dc) {
      dc->lpVtbl->Release(dc);
   }
   if (tex) {
      tex->lpVtbl->Release(tex);
   }
   if (!ok) {
      free(r->out.data);
      memset(&r->out, 0, sizeof(r->out));
      return THRD_RUN_FAILED;
   }
   return THRD_RUN_OK;
}

static void
t_thrd_dc_update_box(pdev_t *dut, pdev_t *ref)
{
   thrd_box_res a, b;
   static uint8_t exp[THRD_W * THRD_H * 4u];
   char det[280] = "";
   int ok = 1;

   memset(&a, 0, sizeof(a));
   memset(&b, 0, sizeof(b));
   /* 驱动不支持命令列表时，运行时的模拟会把目的框的偏移错误地施加到源数据（API 页
    * "Calling UpdateSubresource on a Deferred Context" 一节），这时比出来的差异不是驱动的行为。 */
   if (g_thrd_dut_cmdlists == 0) {
      test_skip("thrd_dc_update_box", "runtime_emulation_known_issue (dut DriverCommandLists=0)");
      return;
   }
   g_step = "thrd_dc_update_box dut";
   const int ds = thrd_dc_update_box_side(dut, &a);
   const int run_ref = g_thrd_ref_cmdlists != 0;
   g_step = "thrd_dc_update_box ref";
   const int rs = run_ref ? thrd_dc_update_box_side(ref, &b) : THRD_RUN_UNSUPPORTED;
   if (ds != THRD_RUN_OK) {
      snprintf(det, sizeof(det), "dut %s failed hr=0x%08lx", a.stage ? a.stage : "?", (unsigned long)a.hr);
      test_fail("thrd_dc_update_box", det);
      free(a.out.data);
      free(b.out.data);
      return;
   }
   thrd_fill_image(exp, THRD_W, THRD_H, 0, 64, 128, 255);
   for (unsigned y = THRD_BOX_T; y < THRD_BOX_B; y++) {
      for (unsigned x = THRD_BOX_L; x < THRD_BOX_R; x++) {
         uint8_t *p = exp + ((size_t)y * THRD_W + x) * 4u;
         p[0] = 255;
         p[1] = 128;
         p[2] = 0;
         p[3] = 255;
      }
   }
   if (!thrd_cmp_image(&a.out, exp, THRD_W, THRD_H, "dut vs expected", det, sizeof(det))) {
      ok = 0;
   } else if (rs == THRD_RUN_OK && !thrd_cmp_pair(&a.out, &b.out, THRD_W, THRD_H, det, sizeof(det))) {
      ok = 0;
   }
   if (rs != THRD_RUN_OK) {
      if (!run_ref) {
         printf("    NOTE: thrd_dc_update_box ref not run: ref DriverCommandLists=0 has the runtime emulation "
                "known issue; dut only\n");
      } else {
         printf("    NOTE: thrd_dc_update_box ref not run: %s hr=0x%08lx\n", b.stage ? b.stage : "?",
                (unsigned long)b.hr);
      }
      fflush(stdout);
   }
   if (ok) {
      test_pass("thrd_dc_update_box", "box (8,4)-(40,20) updated on deferred context; 512 pixels changed, "
                                     "3584 pixels unchanged");
   } else {
      test_fail("thrd_dc_update_box", det);
   }
   free(a.out.data);
   free(b.out.data);
}

/* ---- thrd_dc_nested --------------------------------------------------------------------------------- */

static int
thrd_dc_nested_side(pdev_t *d, const thrd_blobs *bl, rb_t *out, HRESULT *hr, const char **stage)
{
   thrd_rt rt;
   thrd_gfx g;
   thrd_vtx v[3];
   ID3D11Buffer *vb = NULL;
   ID3D11CommandList *lista = NULL, *listb = NULL;
   ID3D11DeviceContext *dca = NULL, *dcb = NULL;
   D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)THRD_W, (float)THRD_H, 0.0f, 1.0f };
   float red[4] = { 1.0f, 0.0f, 0.0f, 1.0f };
   UINT stride = (UINT)sizeof(thrd_vtx), offset = 0;
   int ok = 0;

   memset(&rt, 0, sizeof(rt));
   memset(&g, 0, sizeof(g));
   memset(out, 0, sizeof(*out));
   *stage = "create render target";
   if (!thrd_mk_rt(d, THRD_W, THRD_H, &rt, hr)) {
      goto done;
   }
   *stage = "create shaders";
   g = thrd_gfx_mk(d, bl->vs, bl->ps_solid, hr);
   if (!g.vs || !g.ps || !g.layout || !g.rs) {
      goto done;
   }
   thrd_full_quad(v, 0.0f, 1.0f, 0.0f);
   *stage = "create vertex buffer";
   vb = thrd_mk_vb(d->dev, v, 3, hr);
   if (!vb) {
      goto done;
   }
   *stage = "deferred context A";
   *hr = d->dev->lpVtbl->CreateDeferredContext(d->dev, 0, &dca);
   if (FAILED(*hr) || !dca) {
      dca = NULL;
      goto done;
   }
   dca->lpVtbl->OMSetRenderTargets(dca, 1, &rt.rtv, NULL);
   dca->lpVtbl->RSSetViewports(dca, 1, &vp);
   dca->lpVtbl->ClearRenderTargetView(dca, rt.rtv, red);
   *stage = "FinishCommandList a";
   *hr = dca->lpVtbl->FinishCommandList(dca, FALSE, &lista);
   if (FAILED(*hr) || !lista) {
      goto done;
   }
   *stage = "deferred context B";
   *hr = d->dev->lpVtbl->CreateDeferredContext(d->dev, 0, &dcb);
   if (FAILED(*hr) || !dcb) {
      dcb = NULL;
      goto done;
   }
   /* B 先把 a 并进来，再画一遍绿。 */
   *stage = "merge list a into B";
   dcb->lpVtbl->ExecuteCommandList(dcb, lista, FALSE);
   dcb->lpVtbl->OMSetRenderTargets(dcb, 1, &rt.rtv, NULL);
   dcb->lpVtbl->RSSetViewports(dcb, 1, &vp);
   dcb->lpVtbl->RSSetState(dcb, g.rs);
   dcb->lpVtbl->IASetInputLayout(dcb, g.layout);
   dcb->lpVtbl->IASetPrimitiveTopology(dcb, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   dcb->lpVtbl->IASetVertexBuffers(dcb, 0, 1, &vb, &stride, &offset);
   dcb->lpVtbl->VSSetShader(dcb, g.vs, NULL, 0);
   dcb->lpVtbl->PSSetShader(dcb, g.ps, NULL, 0);
   dcb->lpVtbl->Draw(dcb, 3, 0);
   *stage = "FinishCommandList b";
   *hr = dcb->lpVtbl->FinishCommandList(dcb, FALSE, &listb);
   if (FAILED(*hr) || !listb) {
      goto done;
   }
   *stage = "ExecuteCommandList b";
   d->ctx->lpVtbl->ExecuteCommandList(d->ctx, listb, FALSE);
   *stage = "readback";
   if (!readback_tex2d(d->dev, d->ctx, rt.tex, out, hr)) {
      goto done;
   }
   ok = 1;
done:
   if (listb) {
      listb->lpVtbl->Release(listb);
   }
   if (lista) {
      lista->lpVtbl->Release(lista);
   }
   if (dcb) {
      dcb->lpVtbl->Release(dcb);
   }
   if (dca) {
      dca->lpVtbl->Release(dca);
   }
   if (vb) {
      vb->lpVtbl->Release(vb);
   }
   thrd_gfx_free(&g);
   thrd_rt_free(&rt);
   if (!ok) {
      free(out->data);
      memset(out, 0, sizeof(*out));
      return THRD_RUN_FAILED;
   }
   return THRD_RUN_OK;
}

static void
t_thrd_dc_nested(pdev_t *dut, pdev_t *ref, const thrd_blobs *bl)
{
   rb_t a, b;
   HRESULT dhr = S_OK, rhr = S_OK;
   const char *ds = NULL, *rs = NULL;
   static uint8_t exp[THRD_W * THRD_H * 4u];
   char det[240] = "";
   int ok = 1;

   memset(&a, 0, sizeof(a));
   memset(&b, 0, sizeof(b));
   g_step = "thrd_dc_nested dut";
   const int dst = thrd_dc_nested_side(dut, bl, &a, &dhr, &ds);
   g_step = "thrd_dc_nested ref";
   const int rst = thrd_dc_nested_side(ref, bl, &b, &rhr, &rs);
   if (dst != THRD_RUN_OK) {
      snprintf(det, sizeof(det), "dut %s failed hr=0x%08lx", ds ? ds : "?", (unsigned long)dhr);
      test_fail("thrd_dc_nested", det);
      free(a.data);
      free(b.data);
      return;
   }
   thrd_fill_image(exp, THRD_W, THRD_H, 0, 255, 0, 255);
   if (!thrd_cmp_image(&a, exp, THRD_W, THRD_H, "dut vs expected", det, sizeof(det))) {
      ok = 0;
   } else if (rst == THRD_RUN_OK && !thrd_cmp_pair(&a, &b, THRD_W, THRD_H, det, sizeof(det))) {
      ok = 0;
   }
   if (rst != THRD_RUN_OK) {
      printf("    NOTE: thrd_dc_nested ref not run: %s hr=0x%08lx\n", rs ? rs : "?", (unsigned long)rhr);
      fflush(stdout);
   }
   if (ok) {
      test_pass("thrd_dc_nested", "B executes a then draws; b on the immediate context is all green, 4096 pixels");
   } else {
      test_fail("thrd_dc_nested", det);
   }
   free(a.data);
   free(b.data);
}

/* ---- thrd_dc_query ---------------------------------------------------------------------------------- */

typedef struct {
   int status;
   const char *stage;
   HRESULT hr;
   UINT64 samples;
   rb_t out;
} thrd_query_res;

static int
thrd_dc_query_side(pdev_t *d, const thrd_blobs *bl, thrd_query_res *r)
{
   thrd_rt rt;
   thrd_gfx g;
   thrd_vtx v[3];
   ID3D11Buffer *vb = NULL;
   ID3D11CommandList *list = NULL;
   ID3D11DeviceContext *dc = NULL;
   ID3D11Query *query = NULL;
   D3D11_QUERY_DESC qd;
   D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)THRD_W, (float)THRD_H, 0.0f, 1.0f };
   float black[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
   UINT stride = (UINT)sizeof(thrd_vtx), offset = 0;
   int ok = 0;

   memset(r, 0, sizeof(*r));
   memset(&rt, 0, sizeof(rt));
   memset(&g, 0, sizeof(g));
   r->stage = "create render target";
   if (!thrd_mk_rt(d, THRD_W, THRD_H, &rt, &r->hr)) {
      goto done;
   }
   r->stage = "create shaders";
   g = thrd_gfx_mk(d, bl->vs, bl->ps_solid, &r->hr);
   if (!g.vs || !g.ps || !g.layout || !g.rs) {
      goto done;
   }
   thrd_full_quad(v, 0.0f, 1.0f, 0.0f);
   r->stage = "create vertex buffer";
   vb = thrd_mk_vb(d->dev, v, 3, &r->hr);
   if (!vb) {
      goto done;
   }
   r->stage = "create query";
   memset(&qd, 0, sizeof(qd));
   qd.Query = D3D11_QUERY_OCCLUSION;
   r->hr = d->dev->lpVtbl->CreateQuery(d->dev, &qd, &query);
   if (FAILED(r->hr) || !query) {
      goto done;
   }
   r->stage = "CreateDeferredContext";
   r->hr = d->dev->lpVtbl->CreateDeferredContext(d->dev, 0, &dc);
   if (FAILED(r->hr) || !dc) {
      dc = NULL;
      goto done;
   }
   r->stage = "record";
   dc->lpVtbl->OMSetRenderTargets(dc, 1, &rt.rtv, NULL);
   dc->lpVtbl->RSSetViewports(dc, 1, &vp);
   dc->lpVtbl->RSSetState(dc, g.rs);
   dc->lpVtbl->IASetInputLayout(dc, g.layout);
   dc->lpVtbl->IASetPrimitiveTopology(dc, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   dc->lpVtbl->IASetVertexBuffers(dc, 0, 1, &vb, &stride, &offset);
   dc->lpVtbl->VSSetShader(dc, g.vs, NULL, 0);
   dc->lpVtbl->PSSetShader(dc, g.ps, NULL, 0);
   dc->lpVtbl->ClearRenderTargetView(dc, rt.rtv, black);
   dc->lpVtbl->Begin(dc, (ID3D11Asynchronous *)query);
   dc->lpVtbl->Draw(dc, 3, 0);
   dc->lpVtbl->End(dc, (ID3D11Asynchronous *)query);
   r->stage = "FinishCommandList";
   r->hr = dc->lpVtbl->FinishCommandList(dc, FALSE, &list);
   if (FAILED(r->hr) || !list) {
      goto done;
   }
   r->stage = "ExecuteCommandList";
   d->ctx->lpVtbl->ExecuteCommandList(d->ctx, list, FALSE);
   /* 遮挡查询的数据宽度按 d3d11probe 的 query_occl 取 8 字节（这个运行时按 8 字节写回），
    * 只给 4 字节时 GetData 报 E_INVALIDARG（电脑实测）。 */
   r->stage = "GetData";
   r->samples = 0;
   for (int i = 0; i < 5000; i++) {
      r->hr = d->ctx->lpVtbl->GetData(d->ctx, (ID3D11Asynchronous *)query, &r->samples, (UINT)sizeof(r->samples), 0);
      if (r->hr != S_FALSE) {
         break;
      }
      Sleep(1);
   }
   if (FAILED(r->hr)) {
      goto done;
   }
   r->stage = "readback";
   if (!readback_tex2d(d->dev, d->ctx, rt.tex, &r->out, &r->hr)) {
      goto done;
   }
   ok = 1;
done:
   if (list) {
      list->lpVtbl->Release(list);
   }
   if (dc) {
      dc->lpVtbl->Release(dc);
   }
   if (query) {
      query->lpVtbl->Release(query);
   }
   if (vb) {
      vb->lpVtbl->Release(vb);
   }
   thrd_gfx_free(&g);
   thrd_rt_free(&rt);
   if (!ok) {
      free(r->out.data);
      memset(&r->out, 0, sizeof(r->out));
      return THRD_RUN_FAILED;
   }
   return THRD_RUN_OK;
}

static void
t_thrd_dc_query(pdev_t *dut, pdev_t *ref, const thrd_blobs *bl)
{
   thrd_query_res a, b;
   static uint8_t exp[THRD_W * THRD_H * 4u];
   char det[260] = "";
   int ok = 1;

   g_step = "thrd_dc_query dut";
   const int ds = thrd_dc_query_side(dut, bl, &a);
   g_step = "thrd_dc_query ref";
   const int rs = thrd_dc_query_side(ref, bl, &b);
   if (ds != THRD_RUN_OK) {
      snprintf(det, sizeof(det), "dut %s failed hr=0x%08lx", a.stage ? a.stage : "?", (unsigned long)a.hr);
      test_fail("thrd_dc_query", det);
      free(a.out.data);
      free(b.out.data);
      return;
   }
   if (a.samples != THRD_W * THRD_H) {
      snprintf(det, sizeof(det), "dut occlusion query samples=%llu want %u", (unsigned long long)a.samples,
               (unsigned)(THRD_W * THRD_H));
      ok = 0;
   } else {
      thrd_fill_image(exp, THRD_W, THRD_H, 0, 255, 0, 255);
      if (!thrd_cmp_image(&a.out, exp, THRD_W, THRD_H, "dut vs expected", det, sizeof(det))) {
         ok = 0;
      } else if (rs == THRD_RUN_OK && a.samples != b.samples) {
         snprintf(det, sizeof(det), "dut samples=%llu ref samples=%llu", (unsigned long long)a.samples, (unsigned long long)b.samples);
         ok = 0;
      } else if (rs == THRD_RUN_OK && !thrd_cmp_pair(&a.out, &b.out, THRD_W, THRD_H, det, sizeof(det))) {
         ok = 0;
      }
   }
   if (rs != THRD_RUN_OK) {
      printf("    NOTE: thrd_dc_query ref not run: %s hr=0x%08lx\n", b.stage ? b.stage : "?", (unsigned long)b.hr);
      fflush(stdout);
   }
   if (ok) {
      snprintf(det, sizeof(det), "occlusion query samples=%llu, 4096 pixels green", (unsigned long long)a.samples);
      test_pass("thrd_dc_query", det);
   } else {
      test_fail("thrd_dc_query", det);
   }
   free(a.out.data);
   free(b.out.data);
}

/* ---- thrd_dc_reuse ---------------------------------------------------------------------------------- */

typedef struct {
   int status;
   const char *stage;
   HRESULT hr;
   HRESULT removed;
   rb_t out;
} thrd_reuse_res;

static int
thrd_dc_reuse_side(pdev_t *d, rb_t *out, HRESULT *hr, const char **stage, HRESULT *removed)
{
   thrd_rt rt;
   ID3D11CommandList *list = NULL;
   ID3D11DeviceContext *dc = NULL;
   D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)THRD_W, (float)THRD_H, 0.0f, 1.0f };
   float green[4] = { 0.0f, 1.0f, 0.0f, 1.0f };
   int ok = 0;

   memset(&rt, 0, sizeof(rt));
   memset(out, 0, sizeof(*out));
   *stage = "create render target";
   if (!thrd_mk_rt(d, THRD_W, THRD_H, &rt, hr)) {
      goto done;
   }
   *stage = "CreateDeferredContext";
   *hr = d->dev->lpVtbl->CreateDeferredContext(d->dev, 0, &dc);
   if (FAILED(*hr) || !dc) {
      dc = NULL;
      goto done;
   }
   /* 100 个只含一次清除的列表，逐个执行后释放。清除色逐项不同，读回抓最后一次。 */
   for (unsigned i = 0; i < 100u; i++) {
      float c[4];
      c[0] = (float)i / 255.0f;
      c[1] = 0.0f;
      c[2] = 0.0f;
      c[3] = 1.0f;
      *stage = "record clear list";
      dc->lpVtbl->OMSetRenderTargets(dc, 1, &rt.rtv, NULL);
      dc->lpVtbl->RSSetViewports(dc, 1, &vp);
      dc->lpVtbl->ClearRenderTargetView(dc, rt.rtv, c);
      *stage = "FinishCommandList";
      *hr = dc->lpVtbl->FinishCommandList(dc, FALSE, &list);
      if (FAILED(*hr) || !list) {
         goto done;
      }
      *stage = "execute clear list";
      d->ctx->lpVtbl->ExecuteCommandList(d->ctx, list, FALSE);
      list->lpVtbl->Release(list);
      list = NULL;
   }
   /* 再把同一个列表执行 3 次：命令列表不可变，可以重复执行。 */
   *stage = "record final list";
   dc->lpVtbl->OMSetRenderTargets(dc, 1, &rt.rtv, NULL);
   dc->lpVtbl->RSSetViewports(dc, 1, &vp);
   dc->lpVtbl->ClearRenderTargetView(dc, rt.rtv, green);
   *stage = "FinishCommandList final";
   *hr = dc->lpVtbl->FinishCommandList(dc, FALSE, &list);
   if (FAILED(*hr) || !list) {
      goto done;
   }
   for (int i = 0; i < 3; i++) {
      *stage = "execute final list";
      d->ctx->lpVtbl->ExecuteCommandList(d->ctx, list, FALSE);
   }
   *stage = "readback";
   if (!readback_tex2d(d->dev, d->ctx, rt.tex, out, hr)) {
      goto done;
   }
   *removed = thrd_removed(d);
   ok = 1;
done:
   if (list) {
      list->lpVtbl->Release(list);
   }
   if (dc) {
      dc->lpVtbl->Release(dc);
   }
   thrd_rt_free(&rt);
   if (!ok) {
      free(out->data);
      memset(out, 0, sizeof(*out));
      return THRD_RUN_FAILED;
   }
   return THRD_RUN_OK;
}

static void
t_thrd_dc_reuse(pdev_t *dut, pdev_t *ref)
{
   rb_t a, b;
   HRESULT dhr = S_OK, rhr = S_OK, drem = S_OK, rrem = S_OK;
   const char *ds = NULL, *rs = NULL;
   static uint8_t exp[THRD_W * THRD_H * 4u];
   char det[260] = "";
   int ok = 1;

   memset(&a, 0, sizeof(a));
   memset(&b, 0, sizeof(b));
   g_step = "thrd_dc_reuse dut";
   const int dst = thrd_dc_reuse_side(dut, &a, &dhr, &ds, &drem);
   g_step = "thrd_dc_reuse ref";
   const int rst = thrd_dc_reuse_side(ref, &b, &rhr, &rs, &rrem);
   if (dst != THRD_RUN_OK) {
      snprintf(det, sizeof(det), "dut %s failed hr=0x%08lx", ds ? ds : "?", (unsigned long)dhr);
      test_fail("thrd_dc_reuse", det);
      free(a.data);
      free(b.data);
      return;
   }
   if (drem != S_OK) {
      snprintf(det, sizeof(det), "dut device removed during 100 reused lists, reason=0x%08lx", (unsigned long)drem);
      ok = 0;
   } else {
      thrd_fill_image(exp, THRD_W, THRD_H, 0, 255, 0, 255);
      if (!thrd_cmp_image(&a, exp, THRD_W, THRD_H, "dut vs expected", det, sizeof(det))) {
         ok = 0;
      } else if (rst == THRD_RUN_OK && !thrd_cmp_pair(&a, &b, THRD_W, THRD_H, det, sizeof(det))) {
         ok = 0;
      }
   }
   if (rst != THRD_RUN_OK) {
      printf("    NOTE: thrd_dc_reuse ref not run: %s hr=0x%08lx\n", rs ? rs : "?", (unsigned long)rhr);
      fflush(stdout);
   }
   if (ok) {
      test_pass("thrd_dc_reuse", "100 single-clear lists executed and released, last list executed 3 times; "
                                 "4096 pixels green, no device removal");
   } else {
      test_fail("thrd_dc_reuse", det);
   }
   free(a.data);
   free(b.data);
}

/* ---- thrd_dc_threads -------------------------------------------------------------------------------- */

typedef struct {
   pdev_t *d;
   ID3D11VertexShader *vs;
   ID3D11PixelShader *ps;
   ID3D11InputLayout *layout;
   ID3D11RasterizerState *rs;
   ID3D11RenderTargetView *rtv;
   int thread_id;
   int ok;
   const char *stage;
   HRESULT hr;
   ID3D11CommandList *lists[THRD_DC_LISTS];
   ID3D11Buffer *vbs[THRD_DC_LISTS];
} thrd_rec_job;

static DWORD WINAPI
thrd_rec_thread(LPVOID p)
{
   thrd_rec_job *j = (thrd_rec_job *)p;
   ID3D11DeviceContext *dc = NULL;
   D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)THRD_W, (float)THRD_H, 0.0f, 1.0f };
   UINT stride = (UINT)sizeof(thrd_vtx);
   UINT offset = 0;
   int i;

   j->ok = 0;
   j->stage = "CreateDeferredContext";
   j->hr = j->d->dev->lpVtbl->CreateDeferredContext(j->d->dev, 0, &dc);
   if (FAILED(j->hr) || !dc) {
      return 0;
   }
   for (i = 0; i < THRD_DC_LISTS; i++) {
      thrd_vtx v[6];
      thrd_cell_quad((unsigned)(j->thread_id * THRD_DC_LISTS + i), j->thread_id, v);
      j->stage = "create vertex buffer";
      j->vbs[i] = thrd_mk_vb(j->d->dev, v, 6, &j->hr);
      if (!j->vbs[i]) {
         dc->lpVtbl->Release(dc);
         return 0;
      }
      /* 每个列表都要自己设一遍全部状态：FinishCommandList(FALSE) 之后延迟上下文回到缺省状态。 */
      j->stage = "record";
      dc->lpVtbl->OMSetRenderTargets(dc, 1, &j->rtv, NULL);
      dc->lpVtbl->RSSetViewports(dc, 1, &vp);
      dc->lpVtbl->RSSetState(dc, j->rs);
      dc->lpVtbl->IASetInputLayout(dc, j->layout);
      dc->lpVtbl->IASetPrimitiveTopology(dc, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      dc->lpVtbl->IASetVertexBuffers(dc, 0, 1, &j->vbs[i], &stride, &offset);
      dc->lpVtbl->VSSetShader(dc, j->vs, NULL, 0);
      dc->lpVtbl->PSSetShader(dc, j->ps, NULL, 0);
      dc->lpVtbl->Draw(dc, 6, 0);
      j->stage = "FinishCommandList";
      j->hr = dc->lpVtbl->FinishCommandList(dc, FALSE, &j->lists[i]);
      if (FAILED(j->hr) || !j->lists[i]) {
         dc->lpVtbl->Release(dc);
         return 0;
      }
   }
   dc->lpVtbl->Release(dc);
   j->ok = 1;
   return 0;
}

/* 一张 64×64 图的期望值：每线程 50 个 4×4 方块，按上面的格子与颜色表。 */
static void
thrd_threads_expected(uint8_t *img)
{
   static const unsigned cols[THRD_DC_THREADS][4] = { { 255, 0, 0, 255 }, { 0, 255, 0, 255 },
                                                      { 0, 0, 255, 255 }, { 255, 255, 0, 255 } };
   thrd_fill_image(img, THRD_W, THRD_H, 0, 0, 0, 255);
   for (int t = 0; t < THRD_DC_THREADS; t++) {
      for (int i = 0; i < THRD_DC_LISTS; i++) {
         const unsigned n = (unsigned)(t * THRD_DC_LISTS + i);
         const unsigned gx = n % THRD_DC_GRID;
         const unsigned gy = n / THRD_DC_GRID;
         for (unsigned y = 0; y < THRD_DC_CELL; y++) {
            for (unsigned x = 0; x < THRD_DC_CELL; x++) {
               uint8_t *p = img + ((size_t)(gy * THRD_DC_CELL + y) * THRD_W + gx * THRD_DC_CELL + x) * 4u;
               p[0] = (uint8_t)cols[t][0];
               p[1] = (uint8_t)cols[t][1];
               p[2] = (uint8_t)cols[t][2];
               p[3] = (uint8_t)cols[t][3];
            }
         }
      }
   }
}

static int
thrd_dc_threads_side(pdev_t *d, const thrd_blobs *bl, rb_t *out, HRESULT *hr, const char **stage, int *bad_thread)
{
   thrd_rt rt;
   thrd_gfx g;
   thrd_rec_job jobs[THRD_DC_THREADS];
   HANDLE handles[THRD_DC_THREADS];
   float black[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
   int nthreads = 0;
   int ok = 0;

   memset(&rt, 0, sizeof(rt));
   memset(&g, 0, sizeof(g));
   memset(jobs, 0, sizeof(jobs));
   memset(handles, 0, sizeof(handles));
   memset(out, 0, sizeof(*out));
   *bad_thread = -1;
   *stage = "create render target";
   if (!thrd_mk_rt(d, THRD_W, THRD_H, &rt, hr)) {
      goto done;
   }
   *stage = "create shaders";
   g = thrd_gfx_mk(d, bl->vs, bl->ps_solid, hr);
   if (!g.vs || !g.ps || !g.layout || !g.rs) {
      goto done;
   }
   /* 主线程先清一次黑底；各列表只画方块，不设自己的清屏色。 */
   d->ctx->lpVtbl->OMSetRenderTargets(d->ctx, 1, &rt.rtv, NULL);
   d->ctx->lpVtbl->ClearRenderTargetView(d->ctx, rt.rtv, black);
   *stage = "create recording threads";
   for (int t = 0; t < THRD_DC_THREADS; t++) {
      jobs[t].d = d;
      jobs[t].vs = g.vs;
      jobs[t].ps = g.ps;
      jobs[t].layout = g.layout;
      jobs[t].rs = g.rs;
      jobs[t].rtv = rt.rtv;
      jobs[t].thread_id = t;
      handles[t] = CreateThread(NULL, 0, thrd_rec_thread, &jobs[t], 0, NULL);
      if (!handles[t]) {
         *hr = HRESULT_FROM_WIN32(GetLastError());
         goto done;
      }
      nthreads++;
   }
   *stage = "wait recording threads";
   WaitForMultipleObjects((DWORD)nthreads, handles, TRUE, INFINITE);
   *stage = "execute lists";
   for (int t = 0; t < THRD_DC_THREADS; t++) {
      if (!jobs[t].ok) {
         *bad_thread = t;
         *stage = jobs[t].stage ? jobs[t].stage : "recording thread";
         *hr = jobs[t].hr;
         goto done;
      }
      for (int i = 0; i < THRD_DC_LISTS; i++) {
         d->ctx->lpVtbl->ExecuteCommandList(d->ctx, jobs[t].lists[i], FALSE);
      }
   }
   *stage = "readback";
   if (!readback_tex2d(d->dev, d->ctx, rt.tex, out, hr)) {
      goto done;
   }
   ok = 1;
done:
   /* 失败路径可能仍有线程在录制：先等它们结束，再释放它们用到的列表与顶点缓冲。 */
   if (nthreads > 0) {
      WaitForMultipleObjects((DWORD)nthreads, handles, TRUE, INFINITE);
   }
   for (int t = 0; t < THRD_DC_THREADS; t++) {
      if (handles[t]) {
         CloseHandle(handles[t]);
      }
      for (int i = 0; i < THRD_DC_LISTS; i++) {
         if (jobs[t].lists[i]) {
            jobs[t].lists[i]->lpVtbl->Release(jobs[t].lists[i]);
            jobs[t].lists[i] = NULL;
         }
         if (jobs[t].vbs[i]) {
            jobs[t].vbs[i]->lpVtbl->Release(jobs[t].vbs[i]);
            jobs[t].vbs[i] = NULL;
         }
      }
   }
   thrd_gfx_free(&g);
   thrd_rt_free(&rt);
   if (!ok) {
      free(out->data);
      memset(out, 0, sizeof(*out));
      return THRD_RUN_FAILED;
   }
   return THRD_RUN_OK;
}

static void
t_thrd_dc_threads(pdev_t *dut, pdev_t *ref, const thrd_blobs *bl)
{
   rb_t a, b;
   HRESULT dhr = S_OK, rhr = S_OK;
   const char *ds = NULL, *rs = NULL;
   int dbad = -1, rbad = -1;
   static uint8_t exp[THRD_W * THRD_H * 4u];
   char det[300] = "";
   int ok = 1;

   memset(&a, 0, sizeof(a));
   memset(&b, 0, sizeof(b));
   g_step = "thrd_dc_threads dut";
   const int dst = thrd_dc_threads_side(dut, bl, &a, &dhr, &ds, &dbad);
   g_step = "thrd_dc_threads ref";
   const int rst = thrd_dc_threads_side(ref, bl, &b, &rhr, &rs, &rbad);
   if (dst != THRD_RUN_OK) {
      snprintf(det, sizeof(det), "dut thread %d %s failed hr=0x%08lx", dbad, ds ? ds : "?", (unsigned long)dhr);
      test_fail("thrd_dc_threads", det);
      free(a.data);
      free(b.data);
      return;
   }
   thrd_threads_expected(exp);
   if (!thrd_cmp_image(&a, exp, THRD_W, THRD_H, "dut vs expected", det, sizeof(det))) {
      ok = 0;
   } else if (rst == THRD_RUN_OK && !thrd_cmp_pair(&a, &b, THRD_W, THRD_H, det, sizeof(det))) {
      ok = 0;
   }
   if (rst != THRD_RUN_OK) {
      printf("    NOTE: thrd_dc_threads ref not run: thread %d %s hr=0x%08lx\n", rbad, rs ? rs : "?",
             (unsigned long)rhr);
      fflush(stdout);
   }
   if (ok) {
      test_pass("thrd_dc_threads", "4 threads record 50 lists each, executed in order; 200 cells, "
                                   "4096 pixels match expected and reference");
   } else {
      test_fail("thrd_dc_threads", det);
   }
   free(a.data);
   free(b.data);
}

/* ---- thrd_create_mt -------------------------------------------------------------------------------- */

typedef struct {
   ID3D11Device *dev;
   int ok;
   const char *stage;
   HRESULT hr;
} thrd_crt_job;

static DWORD WINAPI
thrd_crt_thread(LPVOID p)
{
   thrd_crt_job *j = (thrd_crt_job *)p;
   D3D11_BUFFER_DESC bd;
   D3D11_SHADER_RESOURCE_VIEW_DESC sd;
   D3D11_SAMPLER_DESC sp;
   memset(&bd, 0, sizeof(bd));
   bd.ByteWidth = 256;
   bd.Usage = D3D11_USAGE_DEFAULT;
   bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
   memset(&sd, 0, sizeof(sd));
   sd.Format = DXGI_FORMAT_R32_FLOAT;
   sd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
   sd.Buffer.FirstElement = 0;
   sd.Buffer.NumElements = 64;
   memset(&sp, 0, sizeof(sp));
   sp.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
   sp.AddressU = D3D11_TEXTURE_ADDRESS_WRAP;
   sp.AddressV = D3D11_TEXTURE_ADDRESS_WRAP;
   sp.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
   sp.ComparisonFunc = D3D11_COMPARISON_NEVER;
   sp.MinLOD = 0.0f;
   sp.MaxLOD = D3D11_FLOAT32_MAX;
   sp.MaxAnisotropy = 1;
   j->ok = 0;
   for (int i = 0; i < THRD_MT_ITERS; i++) {
      ID3D11Buffer *cbuf = NULL, *sbuf = NULL;
      ID3D11ShaderResourceView *srv = NULL;
      ID3D11SamplerState *samp = NULL;
      j->stage = "CreateBuffer(constant)";
      j->hr = j->dev->lpVtbl->CreateBuffer(j->dev, &bd, NULL, &cbuf);
      if (FAILED(j->hr) || !cbuf) {
         return 0;
      }
      /* 常量缓冲不能与其它绑定标志合用，SRV 建在另一个缓冲上。 */
      bd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
      j->stage = "CreateBuffer(shader resource)";
      j->hr = j->dev->lpVtbl->CreateBuffer(j->dev, &bd, NULL, &sbuf);
      if (FAILED(j->hr) || !sbuf) {
         cbuf->lpVtbl->Release(cbuf);
         return 0;
      }
      j->stage = "CreateShaderResourceView";
      j->hr = j->dev->lpVtbl->CreateShaderResourceView(j->dev, (ID3D11Resource *)sbuf, &sd, &srv);
      if (FAILED(j->hr) || !srv) {
         sbuf->lpVtbl->Release(sbuf);
         cbuf->lpVtbl->Release(cbuf);
         return 0;
      }
      j->stage = "CreateSamplerState";
      j->hr = j->dev->lpVtbl->CreateSamplerState(j->dev, &sp, &samp);
      if (FAILED(j->hr) || !samp) {
         srv->lpVtbl->Release(srv);
         sbuf->lpVtbl->Release(sbuf);
         cbuf->lpVtbl->Release(cbuf);
         return 0;
      }
      samp->lpVtbl->Release(samp);
      srv->lpVtbl->Release(srv);
      sbuf->lpVtbl->Release(sbuf);
      cbuf->lpVtbl->Release(cbuf);
      bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
   }
   j->ok = 1;
   return 0;
}

typedef struct {
   int status;
   const char *stage;
   HRESULT hr;
   unsigned long long elapsed_ms;
   int bad_thread;
   rb_t out;
} thrd_crt_res;

static int
thrd_create_mt_side(pdev_t *d, const thrd_blobs *bl, thrd_crt_res *r)
{
   thrd_rt rt;
   thrd_gfx g;
   thrd_vtx v[3];
   ID3D11Buffer *vb = NULL, *cb = NULL;
   thrd_crt_job jobs[THRD_MT_THREADS];
   HANDLE handles[THRD_MT_THREADS];
   LARGE_INTEGER freq, t0, t1;
   D3D11_BUFFER_DESC bd;
   D3D11_MAPPED_SUBRESOURCE m;
   D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)THRD_W, (float)THRD_H, 0.0f, 1.0f };
   UINT stride = (UINT)sizeof(thrd_vtx), offset = 0;
   int nthreads = 0;
   int ok = 0;

   memset(r, 0, sizeof(*r));
   memset(&rt, 0, sizeof(rt));
   memset(&g, 0, sizeof(g));
   memset(jobs, 0, sizeof(jobs));
   memset(handles, 0, sizeof(handles));
   r->bad_thread = -1;
   r->stage = "create render target";
   if (!thrd_mk_rt(d, THRD_W, THRD_H, &rt, &r->hr)) {
      goto done;
   }
   r->stage = "create shaders";
   g = thrd_gfx_mk(d, bl->vs, bl->ps_cb, &r->hr);
   if (!g.vs || !g.ps || !g.layout || !g.rs) {
      goto done;
   }
   thrd_full_quad(v, 0.0f, 0.0f, 0.0f);
   r->stage = "create vertex buffer";
   vb = thrd_mk_vb(d->dev, v, 3, &r->hr);
   if (!vb) {
      goto done;
   }
   /* 每帧的颜色从一份动态常量缓冲给：前 16 字节是 tint。 */
   r->stage = "create constant buffer";
   memset(&bd, 0, sizeof(bd));
   bd.ByteWidth = 32;
   bd.Usage = D3D11_USAGE_DYNAMIC;
   bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
   bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
   r->hr = d->dev->lpVtbl->CreateBuffer(d->dev, &bd, NULL, &cb);
   if (FAILED(r->hr) || !cb) {
      goto done;
   }
   d->ctx->lpVtbl->OMSetRenderTargets(d->ctx, 1, &rt.rtv, NULL);
   d->ctx->lpVtbl->RSSetViewports(d->ctx, 1, &vp);
   d->ctx->lpVtbl->RSSetState(d->ctx, g.rs);
   d->ctx->lpVtbl->IASetInputLayout(d->ctx, g.layout);
   d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   d->ctx->lpVtbl->IASetVertexBuffers(d->ctx, 0, 1, &vb, &stride, &offset);
   d->ctx->lpVtbl->VSSetShader(d->ctx, g.vs, NULL, 0);
   d->ctx->lpVtbl->PSSetShader(d->ctx, g.ps, NULL, 0);
   d->ctx->lpVtbl->PSSetConstantBuffers(d->ctx, 0, 1, &cb);

   QueryPerformanceFrequency(&freq);
   QueryPerformanceCounter(&t0);
   r->stage = "create creation threads";
   for (int t = 0; t < THRD_MT_THREADS; t++) {
      jobs[t].dev = d->dev;
      handles[t] = CreateThread(NULL, 0, thrd_crt_thread, &jobs[t], 0, NULL);
      if (!handles[t]) {
         r->hr = HRESULT_FROM_WIN32(GetLastError());
         goto done;
      }
      nthreads++;
   }
   /* 主线程同时画 200 帧：每帧清屏并画全屏三角，颜色按帧号变，最后一帧读回。 */
   r->stage = "draw 200 frames";
   for (unsigned f = 0; f < THRD_MT_FRAMES; f++) {
      float c[4];
      c[0] = (float)f / 255.0f;
      c[1] = c[0];
      c[2] = c[0];
      c[3] = 1.0f;
      d->ctx->lpVtbl->ClearRenderTargetView(d->ctx, rt.rtv, c);
      r->hr = d->ctx->lpVtbl->Map(d->ctx, (ID3D11Resource *)cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m);
      if (FAILED(r->hr)) {
         goto done;
      }
      memcpy(m.pData, c, sizeof(c));
      memset((uint8_t *)m.pData + 16, 0, 16);
      d->ctx->lpVtbl->Unmap(d->ctx, (ID3D11Resource *)cb, 0);
      d->ctx->lpVtbl->Draw(d->ctx, 3, 0);
   }
   r->stage = "wait creation threads";
   WaitForMultipleObjects((DWORD)nthreads, handles, TRUE, INFINITE);
   QueryPerformanceCounter(&t1);
   r->elapsed_ms = (unsigned long long)((t1.QuadPart - t0.QuadPart) * 1000 / freq.QuadPart);
   r->stage = "check creation threads";
   for (int t = 0; t < THRD_MT_THREADS; t++) {
      if (!jobs[t].ok) {
         r->bad_thread = t;
         r->stage = jobs[t].stage ? jobs[t].stage : "creation thread";
         r->hr = jobs[t].hr;
         goto done;
      }
   }
   r->stage = "readback";
   if (!readback_tex2d(d->dev, d->ctx, rt.tex, &r->out, &r->hr)) {
      goto done;
   }
   ok = 1;
done:
   /* 失败路径可能仍有线程在建对象：先等它们结束，再关句柄。 */
   if (nthreads > 0) {
      WaitForMultipleObjects((DWORD)nthreads, handles, TRUE, INFINITE);
   }
   for (int t = 0; t < THRD_MT_THREADS; t++) {
      if (handles[t]) {
         CloseHandle(handles[t]);
      }
   }
   if (cb) {
      cb->lpVtbl->Release(cb);
   }
   if (vb) {
      vb->lpVtbl->Release(vb);
   }
   thrd_gfx_free(&g);
   thrd_rt_free(&rt);
   if (!ok) {
      free(r->out.data);
      memset(&r->out, 0, sizeof(r->out));
      return THRD_RUN_FAILED;
   }
   return THRD_RUN_OK;
}

static void
t_thrd_create_mt(pdev_t *dut, pdev_t *ref, const thrd_blobs *bl)
{
   thrd_crt_res a, b;
   static uint8_t exp[THRD_W * THRD_H * 4u];
   char det[300] = "";
   int ok = 1;

   g_step = "thrd_create_mt dut";
   const int ds = thrd_create_mt_side(dut, bl, &a);
   g_step = "thrd_create_mt ref";
   const int rs = thrd_create_mt_side(ref, bl, &b);
   printf("    thrd_create_mt dut elapsed=%llu ms threads=%d iters=%d frames=%d\n", a.elapsed_ms, THRD_MT_THREADS,
          THRD_MT_ITERS, THRD_MT_FRAMES);
   printf("    thrd_create_mt ref elapsed=%llu ms\n", b.elapsed_ms);
   fflush(stdout);
   if (ds != THRD_RUN_OK) {
      snprintf(det, sizeof(det), "dut thread %d %s failed hr=0x%08lx", a.bad_thread, a.stage ? a.stage : "?",
               (unsigned long)a.hr);
      test_fail("thrd_create_mt", det);
      free(a.out.data);
      free(b.out.data);
      return;
   }
   /* 200 帧的最后一帧是 199/255，清屏与着色器输出都是这个值。 */
   thrd_fill_image(exp, THRD_W, THRD_H, 199, 199, 199, 255);
   if (!thrd_cmp_image(&a.out, exp, THRD_W, THRD_H, "dut vs expected", det, sizeof(det))) {
      ok = 0;
   } else if (rs == THRD_RUN_OK && !thrd_cmp_pair(&a.out, &b.out, THRD_W, THRD_H, det, sizeof(det))) {
      ok = 0;
   }
   if (rs != THRD_RUN_OK) {
      printf("    NOTE: thrd_create_mt ref not run: thread %d %s hr=0x%08lx\n", b.bad_thread,
             b.stage ? b.stage : "?", (unsigned long)b.hr);
      fflush(stdout);
   }
   if (ok) {
      snprintf(det, sizeof(det), "8 threads x 200 buffer/SRV/sampler create+release while 200 frames drew; "
                                "4096 pixels match");
      test_pass("thrd_create_mt", det);
   } else {
      test_fail("thrd_create_mt", det);
   }
   free(a.out.data);
   free(b.out.data);
}

/* ---- thrd_destroy_mt ------------------------------------------------------------------------------- */

typedef struct {
   ID3D11Texture2D *tex;
} thrd_rel_job;

static DWORD WINAPI
thrd_rel_thread(LPVOID p)
{
   thrd_rel_job *j = (thrd_rel_job *)p;
   /* 让主线程先把用到这张纹理的绘制提交出去，再释放。 */
   Sleep(1);
   j->tex->lpVtbl->Release(j->tex);
   return 0;
}

typedef struct {
   int status;
   const char *stage;
   HRESULT hr;
   HRESULT removed;
   rb_t out;
} thrd_destroy_res;

static int
thrd_destroy_mt_side(pdev_t *d, const thrd_blobs *bl, thrd_destroy_res *r)
{
   thrd_rt rt;
   thrd_gfx g, g2;
   thrd_vtx v[3], v2[3];
   ID3D11Texture2D *tex = NULL;
   ID3D11ShaderResourceView *srv = NULL;
   ID3D11SamplerState *samp = NULL;
   ID3D11Buffer *vb = NULL, *vb2 = NULL;
   thrd_rel_job rel;
   HANDLE rel_thread = NULL;
   D3D11_TEXTURE2D_DESC td;
   D3D11_SHADER_RESOURCE_VIEW_DESC sd;
   D3D11_SAMPLER_DESC sp;
   D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)THRD_W, (float)THRD_H, 0.0f, 1.0f };
   static uint8_t fill[THRD_W * THRD_H * 4u];
   UINT stride = (UINT)sizeof(thrd_vtx), offset = 0;
   int ok = 0;

   memset(r, 0, sizeof(*r));
   memset(&rt, 0, sizeof(rt));
   memset(&g, 0, sizeof(g));
   memset(&g2, 0, sizeof(g2));
   r->stage = "create render target";
   if (!thrd_mk_rt(d, THRD_W, THRD_H, &rt, &r->hr)) {
      goto done;
   }
   r->stage = "create texture";
   memset(&td, 0, sizeof(td));
   td.Width = THRD_W;
   td.Height = THRD_H;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
   r->hr = d->dev->lpVtbl->CreateTexture2D(d->dev, &td, NULL, &tex);
   if (FAILED(r->hr) || !tex) {
      tex = NULL;
      goto done;
   }
   thrd_fill_image(fill, THRD_W, THRD_H, 0, 255, 0, 255);
   d->ctx->lpVtbl->UpdateSubresource(d->ctx, (ID3D11Resource *)tex, 0, NULL, fill, THRD_W * 4u, 0);
   r->stage = "create srv";
   memset(&sd, 0, sizeof(sd));
   sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
   sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
   sd.Texture2D.MipLevels = 1;
   r->hr = d->dev->lpVtbl->CreateShaderResourceView(d->dev, (ID3D11Resource *)tex, &sd, &srv);
   if (FAILED(r->hr) || !srv) {
      goto done;
   }
   r->stage = "create sampler";
   memset(&sp, 0, sizeof(sp));
   sp.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
   sp.AddressU = D3D11_TEXTURE_ADDRESS_WRAP;
   sp.AddressV = D3D11_TEXTURE_ADDRESS_WRAP;
   sp.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
   sp.ComparisonFunc = D3D11_COMPARISON_NEVER;
   sp.MinLOD = 0.0f;
   sp.MaxLOD = D3D11_FLOAT32_MAX;
   sp.MaxAnisotropy = 1;
   r->hr = d->dev->lpVtbl->CreateSamplerState(d->dev, &sp, &samp);
   if (FAILED(r->hr) || !samp) {
      goto done;
   }
   r->stage = "create shaders";
   g = thrd_gfx_mk(d, bl->vs, bl->ps_tex, &r->hr);
   if (!g.vs || !g.ps || !g.layout || !g.rs) {
      goto done;
   }
   /* 后续帧用顶点色像素着色器：纹理已解绑，不能让采样遮住清屏色。 */
   g2 = thrd_gfx_mk(d, bl->vs, bl->ps_solid, &r->hr);
   if (!g2.vs || !g2.ps || !g2.layout || !g2.rs) {
      goto done;
   }
   thrd_full_quad(v, 0.0f, 1.0f, 0.0f);
   r->stage = "create vertex buffer";
   vb = thrd_mk_vb(d->dev, v, 3, &r->hr);
   if (!vb) {
      goto done;
   }
   thrd_full_quad(v2, 64.0f / 255.0f, 128.0f / 255.0f, 191.0f / 255.0f);
   r->stage = "create frame vertex buffer";
   vb2 = thrd_mk_vb(d->dev, v2, 3, &r->hr);
   if (!vb2) {
      goto done;
   }
   /* 先画一遍采样这张纹理，绘制已提交；随后解绑并让另一个线程释放它。 */
   r->stage = "first draw";
   d->ctx->lpVtbl->OMSetRenderTargets(d->ctx, 1, &rt.rtv, NULL);
   d->ctx->lpVtbl->RSSetViewports(d->ctx, 1, &vp);
   d->ctx->lpVtbl->RSSetState(d->ctx, g.rs);
   d->ctx->lpVtbl->IASetInputLayout(d->ctx, g.layout);
   d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   d->ctx->lpVtbl->IASetVertexBuffers(d->ctx, 0, 1, &vb, &stride, &offset);
   d->ctx->lpVtbl->VSSetShader(d->ctx, g.vs, NULL, 0);
   d->ctx->lpVtbl->PSSetShader(d->ctx, g.ps, NULL, 0);
   d->ctx->lpVtbl->PSSetShaderResources(d->ctx, 0, 1, &srv);
   d->ctx->lpVtbl->PSSetSamplers(d->ctx, 0, 1, &samp);
   d->ctx->lpVtbl->Draw(d->ctx, 3, 0);
   r->stage = "unbind";
   {
      ID3D11ShaderResourceView *none_srv = NULL;
      ID3D11SamplerState *none_samp = NULL;
      d->ctx->lpVtbl->PSSetShaderResources(d->ctx, 0, 1, &none_srv);
      d->ctx->lpVtbl->PSSetSamplers(d->ctx, 0, 1, &none_samp);
   }
   srv->lpVtbl->Release(srv);
   srv = NULL;
   r->stage = "release thread";
   rel.tex = tex;
   rel_thread = CreateThread(NULL, 0, thrd_rel_thread, &rel, 0, NULL);
   if (!rel_thread) {
      r->hr = HRESULT_FROM_WIN32(GetLastError());
      goto done;
   }
   tex = NULL; /* 已交给另一个线程释放 */
   /* 主线程继续绘制 20 帧，再冲批并读回：释放与 GPU 使用交错。 */
   r->stage = "draw while releasing";
   d->ctx->lpVtbl->PSSetShader(d->ctx, g2.ps, NULL, 0);
   d->ctx->lpVtbl->IASetVertexBuffers(d->ctx, 0, 1, &vb2, &stride, &offset);
   for (unsigned f = 0; f < 20u; f++) {
      float c[4] = { 64.0f / 255.0f, 128.0f / 255.0f, 191.0f / 255.0f, 1.0f };
      d->ctx->lpVtbl->ClearRenderTargetView(d->ctx, rt.rtv, c);
      d->ctx->lpVtbl->Draw(d->ctx, 3, 0);
   }
   r->stage = "Flush";
   d->ctx->lpVtbl->Flush(d->ctx);
   WaitForSingleObject(rel_thread, INFINITE);
   r->stage = "readback";
   if (!readback_tex2d(d->dev, d->ctx, rt.tex, &r->out, &r->hr)) {
      goto done;
   }
   r->removed = thrd_removed(d);
   ok = 1;
done:
   if (rel_thread) {
      CloseHandle(rel_thread);
   }
   if (tex) {
      tex->lpVtbl->Release(tex);
   }
   if (srv) {
      srv->lpVtbl->Release(srv);
   }
   if (samp) {
      samp->lpVtbl->Release(samp);
   }
   if (vb) {
      vb->lpVtbl->Release(vb);
   }
   if (vb2) {
      vb2->lpVtbl->Release(vb2);
   }
   thrd_gfx_free(&g);
   thrd_gfx_free(&g2);
   thrd_rt_free(&rt);
   if (!ok) {
      free(r->out.data);
      memset(&r->out, 0, sizeof(r->out));
      return THRD_RUN_FAILED;
   }
   return THRD_RUN_OK;
}

static void
t_thrd_destroy_mt(pdev_t *dut, pdev_t *ref, const thrd_blobs *bl)
{
   thrd_destroy_res a, b;
   static uint8_t exp[THRD_W * THRD_H * 4u];
   char det[280] = "";
   int ok = 1;

   g_step = "thrd_destroy_mt dut";
   const int ds = thrd_destroy_mt_side(dut, bl, &a);
   g_step = "thrd_destroy_mt ref";
   const int rs = thrd_destroy_mt_side(ref, bl, &b);
   if (ds != THRD_RUN_OK) {
      snprintf(det, sizeof(det), "dut %s failed hr=0x%08lx", a.stage ? a.stage : "?", (unsigned long)a.hr);
      test_fail("thrd_destroy_mt", det);
      free(a.out.data);
      free(b.out.data);
      return;
   }
   if (a.removed != S_OK) {
      snprintf(det, sizeof(det), "dut device removed after releasing a texture in use, reason=0x%08lx",
               (unsigned long)a.removed);
      ok = 0;
   } else {
      /* 20 帧的清屏与全屏三角都是 (64/255, 128/255, 191/255)：0x40、0x80、0xBF。 */
      thrd_fill_image(exp, THRD_W, THRD_H, 0x40, 0x80, 0xBF, 255);
      if (!thrd_cmp_image(&a.out, exp, THRD_W, THRD_H, "dut vs expected", det, sizeof(det))) {
         ok = 0;
      } else if (rs == THRD_RUN_OK && !thrd_cmp_pair(&a.out, &b.out, THRD_W, THRD_H, det, sizeof(det))) {
         ok = 0;
      }
   }
   if (rs != THRD_RUN_OK) {
      printf("    NOTE: thrd_destroy_mt ref not run: %s hr=0x%08lx\n", b.stage ? b.stage : "?", (unsigned long)b.hr);
      fflush(stdout);
   }
   if (ok) {
      test_pass("thrd_destroy_mt", "texture released by another thread while the submitted draw was in flight; "
                                   "Flush then readback green-grey, no device removal");
   } else {
      test_fail("thrd_destroy_mt", det);
   }
   free(a.out.data);
   free(b.out.data);
}

/* ---- 整组 ------------------------------------------------------------------------------------------ */

static void
thrd_skip_all(const char *why)
{
   static const char *const names[] = { "thrd_caps",        "thrd_dc_draw",   "thrd_dc_restore", "thrd_dc_inherit",
                                        "thrd_dc_map",     "thrd_dc_update_box", "thrd_dc_nested", "thrd_dc_query",
                                        "thrd_dc_reuse",   "thrd_dc_threads", "thrd_create_mt", "thrd_destroy_mt" };
   for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
      if (probe_only_runs(names[i])) {
         test_skip(names[i], why);
      }
   }
}

static void
t_thrd_all(pdev_t *dut, pdev_t *ref)
{
   static const char *const names[] = { "thrd_caps",        "thrd_dc_draw",   "thrd_dc_restore", "thrd_dc_inherit",
                                        "thrd_dc_map",     "thrd_dc_update_box", "thrd_dc_nested", "thrd_dc_query",
                                        "thrd_dc_reuse",   "thrd_dc_threads", "thrd_create_mt", "thrd_destroy_mt" };
   const size_t nnames = sizeof(names) / sizeof(names[0]);
   thrd_blobs bl;
   int need_shaders = 0;

   if (!probe_only_any(names, (int)nnames)) {
      return;
   }
   /* 记下两侧的 DriverCommandLists：thrd_dc_update_box 按它们决定是否 SKIP、是否与参照侧比对。 */
   {
      D3D11_FEATURE_DATA_THREADING t;
      memset(&t, 0, sizeof(t));
      g_step = "thrd concurrency check";
      if (SUCCEEDED(dut->dev->lpVtbl->CheckFeatureSupport(dut->dev, D3D11_FEATURE_THREADING, &t, (UINT)sizeof(t)))) {
         g_thrd_dut_cmdlists = t.DriverCommandLists ? 1 : 0;
      } else {
         g_thrd_dut_cmdlists = -1;
      }
      memset(&t, 0, sizeof(t));
      if (SUCCEEDED(ref->dev->lpVtbl->CheckFeatureSupport(ref->dev, D3D11_FEATURE_THREADING, &t, (UINT)sizeof(t)))) {
         g_thrd_ref_cmdlists = t.DriverCommandLists ? 1 : 0;
      } else {
         g_thrd_ref_cmdlists = -1;
      }
   }
   if (probe_only_runs("thrd_caps")) {
      t_thrd_caps(dut, ref);
   }
   for (size_t i = 1; i < nnames; i++) {
      if (probe_only_runs(names[i])) {
         need_shaders = 1;
      }
   }
   if (!need_shaders) {
      return;
   }
   g_step = "thrd compile";
   if (!thrd_blobs_load(&bl)) {
      for (size_t i = 1; i < nnames; i++) {
         if (probe_only_runs(names[i])) {
            test_skip(names[i], "no D3DCompile / shader compile failed");
         }
      }
      return;
   }
   if (probe_only_runs("thrd_dc_draw")) {
      t_thrd_dc_draw(dut, ref, &bl);
   }
   if (probe_only_runs("thrd_dc_restore")) {
      t_thrd_dc_restore(dut, ref);
   }
   if (probe_only_runs("thrd_dc_inherit")) {
      t_thrd_dc_inherit(dut, ref, &bl);
   }
   if (probe_only_runs("thrd_dc_map")) {
      t_thrd_dc_map(dut, ref, &bl);
   }
   if (probe_only_runs("thrd_dc_update_box")) {
      t_thrd_dc_update_box(dut, ref);
   }
   if (probe_only_runs("thrd_dc_nested")) {
      t_thrd_dc_nested(dut, ref, &bl);
   }
   if (probe_only_runs("thrd_dc_query")) {
      t_thrd_dc_query(dut, ref, &bl);
   }
   if (probe_only_runs("thrd_dc_reuse")) {
      t_thrd_dc_reuse(dut, ref);
   }
   if (probe_only_runs("thrd_dc_threads")) {
      t_thrd_dc_threads(dut, ref, &bl);
   }
   if (probe_only_runs("thrd_create_mt")) {
      t_thrd_create_mt(dut, ref, &bl);
   }
   if (probe_only_runs("thrd_destroy_mt")) {
      t_thrd_destroy_mt(dut, ref, &bl);
   }
   if (bl.vs) {
      bl.vs->lpVtbl->Release(bl.vs);
   }
   if (bl.ps_solid) {
      bl.ps_solid->lpVtbl->Release(bl.ps_solid);
   }
   if (bl.ps_cb) {
      bl.ps_cb->lpVtbl->Release(bl.ps_cb);
   }
   if (bl.ps_tex) {
      bl.ps_tex->lpVtbl->Release(bl.ps_tex);
   }
}

#endif /* FL11PROBE_THRD_H */
