/*
 * gpu-win/mesa/tests/gfxbench/d3d11bench.c：D3D11 的五个离屏图形性能场景
 * （fill、tex、alu、geom、draws）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：TST-BRD-PERF
 *
 * 场景的工作量、校准、读回期望与输出行都在 bench_common.h，这里只写 D3D11 的设备、
 * 管线与提交方式。渲染目标 1920×1080 R8G8B8A8_UNORM（DEFAULT，另建同格式的 STAGING
 * 用于读回），着色器容器取自 bench_dxbc.h。程序不建窗口、不建交换链、不显示任何画面，
 * 屏幕上不绘制任何内容，因此也没有闪烁画面的问题。
 *
 * 各场景的提交方式：
 *   fill  不用顶点缓冲的盖满三角形（vs_full，顶点序号给出三个角），像素着色器
 *         ps_const；颜色混合 SrcAlpha/InvSrcAlpha，透明度混合 One/InvSrcAlpha；
 *         每次提交先清成 (0,0,0,0)，再叠 K 层。
 *   tex   同一个三角形，ps_tex 采样四次；纹理与采样器按 bench_texel 填成
 *         1024×1024，双线性、重复寻址、最大 LOD 0。
 *   alu   同一个三角形，ps_alu 的 a、b 取自常量缓冲 b1（1、0），循环 256 次。
 *   geom  vs_geom 按顶点序号算格子位置，1,048,576 个三角形一次绘制，ps_green。
 *   draws 20,000 次 Draw(4)（三角带）：方块的四个顶点按 bench_draw_origin 一次填进
 *         不可变顶点缓冲，第 i 次绘制用起始顶点序号 4i 取自己那四个顶点；每次绘制的
 *         颜色用 Map(WRITE_DISCARD) 写 16 字节常量缓冲 b0。计时从第一次 Map 前到
 *         等查询完成。
 *
 * 计时：每次提交 Begin(DISJOINT)、首尾各一个 TIMESTAMP、End(DISJOINT)，GetData
 * 等到完成。Disjoint 为 TRUE 的那一次作废重测，连续三次都为 TRUE 时该场景改用
 * CPU 时间并写一行 NOTE；等查询超过 5 s 按失败处理。读数与离散度由
 * bench_median_spread 取中位数。没有时间戳时用一个 EVENT 查询等到完成。
 *
 * 参数：-s、-T、-r、-h 由 bench_common.h 解析；本程序另有 -a <DXGI 序号>、
 * -luid <高>:<低> 与 -warp。都不给时按 tests\common\adapterpick.h 选：排除
 * IndirectDisplayDevice 为 1 与 RenderSupported 为 0 的适配器，再按说明含 RK3588
 * 且厂商号为 0x50434b52 挑，多个候选时取序号最小的。适配器类型位由
 * D3DKMTQueryAdapterInfo 查得；D3DKMT* 只在 gdi32.dll 里，程序表只链 dxgi 与 d3d11，
 * 所以这三个入口运行时取，不链 gdi32.lib。
 *
 * 输出（英文，行格式见 bench_common.h）：
 *   BENCH-INFO api=d3d11 version=… device="…" vendor=0x… device_id=0x… timer=gpu|cpu
 *   BENCH-ADAPTER index=<n> luid=<高>:<低> via=<pick|luid|index|warp>
 *   BENCH api=d3d11 scene=… value=… unit=… gpu_ms=… cpu_ms=… k=… reps=… spread=… check=…
 *   RESULT summary pass=<p> fail=<f> api=d3d11 device="…"
 * -warp 时 WARP 不在 DXGI 的适配器表里，BENCH-ADAPTER 行的 index 写 -1、via 写 warp。
 *
 * 退出码见 bench_common.h：0 全部通过、1 有场景失败、2 建设备失败、6 没有合适的
 * 适配器、64 用法错误。
 */
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <initguid.h> /* IID_IDXGIFactory1 等 GUID 由本程序给出，不依赖 dxguid.lib */
#include <d3d11.h>
#include <dxgi1_4.h>
#ifndef _NTDEF_
typedef LONG NTSTATUS; /* d3dkmthk.h 要 NTSTATUS，windows.h 不带这个 typedef */
#endif
#include <d3dkmthk.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "adapterpick.h"
#include "bench_common.h"
#include "bench_dxbc.h"

/* 本程序输出的 api 字段 */
#define BENCH_API "d3d11"

/* 等查询的上限：与 d3d11probe 的查询等待同一口径。超过它按失败处理，避免设备卡住
   时程序一直转 */
#define QUERY_WAIT_MS 5000.0

/* 一次测量的结果 */
struct sample {
   double gpu_ms;         /* 两个时间戳之间的距离；gpu_ok 为 0 时无意义 */
   double cpu_ms;         /* 从第一次绘制前到等查询完成的墙钟时间 */
   int gpu_ok;            /* 0 = 这一次数值不能当 GPU 时间用 */
   HRESULT query_hr;      /* 最后一次读取时间戳的 GetData 返回值，放弃这个场景时写进 FAILED 行 */
   int disjoint;          /* DISJOINT 查询报 Disjoint 为 TRUE */
   UINT64 freq;           /* DISJOINT 查询报的频率 */
   int api_ok;            /* 0 = 绘制期间有 API 调用失败或等查询超时 */
   const char *fail_call; /* 失败时的调用名 */
   char fail_status[80];  /* 失败时的返回值或原因 */
};

/* 设备与管线资源：一次建好，五个场景共用 */
struct bench_dev {
   ID3D11Device *dev;
   ID3D11DeviceContext *ctx;

   ID3D11Texture2D *rt;                /* 渲染目标 1920×1080 R8G8B8A8_UNORM */
   ID3D11RenderTargetView *rtv;
   ID3D11Texture2D *staging;           /* 读回用的同格式 STAGING 纹理 */

   ID3D11VertexShader *vs_full;        /* fill、tex、alu 的盖满三角形 */
   ID3D11VertexShader *vs_geom;        /* geom 的格子三角形 */
   ID3D11VertexShader *vs_quad;        /* draws 的方块 */
   ID3D11PixelShader *ps_const;        /* fill */
   ID3D11PixelShader *ps_tex;          /* tex */
   ID3D11PixelShader *ps_alu;          /* alu */
   ID3D11PixelShader *ps_green;        /* geom */
   ID3D11PixelShader *ps_color;        /* draws */
   ID3D11InputLayout *il_quad;         /* draws 的顶点格式（POSITION R32G32_FLOAT） */

   ID3D11Buffer *cb_draw;              /* b0：draws 每次绘制的 16 字节颜色 */
   ID3D11Buffer *cb_alu;               /* b1：alu 的 a、b（1、0） */
   ID3D11Buffer *vb_draws;             /* draws 的 20,000 个方块顶点 */

   ID3D11Texture2D *tex;               /* tex 的 1024×1024 纹理 */
   ID3D11ShaderResourceView *tex_srv;
   ID3D11SamplerState *samp;           /* 双线性、重复寻址、最大 LOD 0 */

   ID3D11BlendState *blend_fill;       /* SrcAlpha/InvSrcAlpha 与 One/InvSrcAlpha */
   ID3D11BlendState *blend_opaque;
   ID3D11RasterizerState *rast;        /* 两面都画：场景不判朝向 */
   ID3D11DepthStencilState *depth_off;

   ID3D11Query *q_dis;                 /* TIMESTAMP_DISJOINT */
   ID3D11Query *q_t0;                  /* TIMESTAMP，首 */
   ID3D11Query *q_t1;                  /* TIMESTAMP，尾 */
   ID3D11Query *q_ev;                  /* EVENT，没有时间戳时用来等到完成 */
};

/* 失败时打一行原因，返回 0 */
#define CHECK_HR(hrvar, expr)                                                                    \
   do {                                                                                          \
      hrvar = (expr);                                                                            \
      if (FAILED(hrvar)) {                                                                       \
         printf("ERROR api=" BENCH_API " call=%s hr=0x%08lx\n", #expr, (unsigned long)hrvar);     \
         goto fail;                                                                              \
      }                                                                                          \
   } while (0)

static double
now_ms(void)
{
   static LARGE_INTEGER freq;
   LARGE_INTEGER counter;

   if (freq.QuadPart == 0)
      QueryPerformanceFrequency(&freq);
   QueryPerformanceCounter(&counter);
   return (double)counter.QuadPart * 1000.0 / (double)freq.QuadPart;
}

/* 等查询回数据：先 Flush 一次再 GetData，最多等 QUERY_WAIT_MS。返回最后一次
   GetData 的 hr；S_FALSE 表示超时 */
static HRESULT
query_wait(ID3D11DeviceContext *ctx, ID3D11Query *q, void *data, UINT size)
{
   const double t0 = now_ms();
   HRESULT hr;

   ctx->lpVtbl->Flush(ctx);
   while ((hr = ctx->lpVtbl->GetData(ctx, (ID3D11Asynchronous *)q, data, size, 0)) == S_FALSE &&
          now_ms() - t0 < QUERY_WAIT_MS)
      Sleep(1);
   return hr;
}

/* ---- 选适配器 ------------------------------------------------------------------------ */

/* D3DKMT 的三个入口。类型位只在缺省选法里用；程序表只链 dxgi 与 d3d11，所以运行时
   从 gdi32.dll 取，不链 gdi32.lib（导入表因此没有 gdi32.dll） */
typedef NTSTATUS(APIENTRY *PFN_OPENADAPTERFROMLUID)(D3DKMT_OPENADAPTERFROMLUID *);
typedef NTSTATUS(APIENTRY *PFN_QUERYADAPTERINFO)(D3DKMT_QUERYADAPTERINFO *);
typedef NTSTATUS(APIENTRY *PFN_CLOSEADAPTER)(D3DKMT_CLOSEADAPTER *);

static struct {
   HMODULE mod;
   PFN_OPENADAPTERFROMLUID open_adapter;
   PFN_QUERYADAPTERINFO query_adapter;
   PFN_CLOSEADAPTER close_adapter;
   DWORD error; /* 取入口失败时的 GetLastError 或 0 */
} g_kmt;

/* 取三个入口；成功返回 1。取不到时 g_kmt.error 写原因，调用方只为每个适配器打一行
   原因、不排除它（与其它探针的处理一致：查不到类型不等于不合适） */
static int
kmt_load(void)
{
   if (g_kmt.open_adapter != NULL)
      return 1;
   g_kmt.mod = LoadLibraryW(L"gdi32.dll");
   if (g_kmt.mod == NULL) {
      g_kmt.error = GetLastError();
      return 0;
   }
   g_kmt.open_adapter =
      (PFN_OPENADAPTERFROMLUID)(void *)GetProcAddress(g_kmt.mod, "D3DKMTOpenAdapterFromLuid");
   g_kmt.query_adapter = (PFN_QUERYADAPTERINFO)(void *)GetProcAddress(g_kmt.mod, "D3DKMTQueryAdapterInfo");
   g_kmt.close_adapter = (PFN_CLOSEADAPTER)(void *)GetProcAddress(g_kmt.mod, "D3DKMTCloseAdapter");
   if (g_kmt.open_adapter == NULL || g_kmt.query_adapter == NULL || g_kmt.close_adapter == NULL) {
      g_kmt.error = GetLastError();
      g_kmt.open_adapter = NULL;
      return 0;
   }
   return 1;
}

/* 查一个适配器的 D3DKMT_ADAPTERTYPE 位：成功返回 0 并给出类型位，失败返回状态码 */
static ULONG
pick_adapter_type(LUID luid, UINT *bits)
{
   D3DKMT_OPENADAPTERFROMLUID oa;
   D3DKMT_QUERYADAPTERINFO q;
   D3DKMT_ADAPTERTYPE at;
   D3DKMT_CLOSEADAPTER ca;
   NTSTATUS st;

   memset(&oa, 0, sizeof(oa));
   oa.AdapterLuid = luid;
   st = g_kmt.open_adapter(&oa);
   if (st != 0)
      return (ULONG)st;
   memset(&at, 0, sizeof(at));
   memset(&q, 0, sizeof(q));
   q.hAdapter = oa.hAdapter;
   q.Type = KMTQAITYPE_ADAPTERTYPE;
   q.pPrivateDriverData = &at;
   q.PrivateDriverDataSize = (UINT)sizeof(at);
   st = g_kmt.query_adapter(&q);
   memset(&ca, 0, sizeof(ca));
   ca.hAdapter = oa.hAdapter;
   g_kmt.close_adapter(&ca);
   if (st != 0)
      return (ULONG)st;
   *bits = at.Value;
   return 0;
}

/* 一个适配器的选法输入（DXGI 枚举出来的） */
struct adapter_info {
   IDXGIAdapter1 *ad;
   DXGI_ADAPTER_DESC1 desc;
   char name[512];
   UINT type_bits;
   int type_ok;
   ULONG type_status;
};

/* 宽字符说明转 UTF-8。转换失败（含缓冲区不够）时写空串，不猜编码 */
static void
desc_to_utf8(const WCHAR *src, char *dst, size_t size)
{
   const int n = WideCharToMultiByte(CP_UTF8, 0, src, -1, dst, (int)size, NULL, NULL);

   if (n <= 0) {
      if (size > 0)
         dst[0] = '\0';
      return;
   }
   dst[size - 1] = '\0';
}

/* 按公共规则选适配器并打每个适配器的理由行；返回选中的序号（没有候选是 -1）。
   规则在 tests\common\adapterpick.h。同一理由只写第一次，后面的写它跟哪一个相同 */
static int
pick_select_adapter(const struct adapter_info *list, int n)
{
   adpick_adapter in[ADPICK_MAX_ADAPTERS];
   adpick_result res;
   int i;

   for (i = 0; i < n && i < ADPICK_MAX_ADAPTERS; ++i) {
      in[i].desc = list[i].name;
      in[i].vendor_id = list[i].desc.VendorId;
      in[i].luid_high = (UINT)list[i].desc.AdapterLuid.HighPart;
      in[i].luid_low = (UINT)list[i].desc.AdapterLuid.LowPart;
      in[i].type_bits = list[i].type_bits;
      in[i].type_query_ok = list[i].type_ok;
      in[i].type_query_status = list[i].type_status;
   }
   adpick_select(in, n, &res);
   for (i = 0; i < n && i < ADPICK_MAX_ADAPTERS; ++i) {
      const char *kind = (i == res.chosen) ? "SELECT"
                         : (res.reason[i] == ADPICK_R_CANDIDATE) ? "NOTE" : "EXCLUDE";
      char tbuf[16];

      if (list[i].type_ok)
         snprintf(tbuf, sizeof(tbuf), "0x%04x", list[i].type_bits);
      else
         snprintf(tbuf, sizeof(tbuf), "?");
      if (res.repeat[i] == 1) {
         printf("    %s adapter[%d]: \"%s\" luid=%08x:%08x type=%s reason=%s\n", kind, i, list[i].name,
                (unsigned)list[i].desc.AdapterLuid.HighPart, (unsigned)list[i].desc.AdapterLuid.LowPart, tbuf,
                adpick_reason_text(res.reason[i], list[i].type_ok));
      } else {
         printf("    %s adapter[%d]: \"%s\" luid=%08x:%08x type=%s reason=same as adapter[%d] (%d)\n", kind, i,
                list[i].name, (unsigned)list[i].desc.AdapterLuid.HighPart,
                (unsigned)list[i].desc.AdapterLuid.LowPart, tbuf, res.first_of_reason[i], res.repeat[i]);
      }
      if (!list[i].type_ok) {
         printf("    NOTE adapter[%d]: \"%s\" luid=%08x:%08x adapter type query failed 0x%08lx\n", i, list[i].name,
                (unsigned)list[i].desc.AdapterLuid.HighPart, (unsigned)list[i].desc.AdapterLuid.LowPart,
                (unsigned long)list[i].type_status);
      }
   }
   return res.chosen;
}

/* ---- 着色器 -------------------------------------------------------------------------- */

static const struct bench_shader_entry *
find_shader(const char *entry)
{
   unsigned i;

   for (i = 0; i < BENCH_DXBC_SHADER_COUNT; i++) {
      if (strcmp(bench_dxbc_shaders[i].entry, entry) == 0)
         return &bench_dxbc_shaders[i];
   }
   return NULL;
}

/* 按入口名建顶点着色器；找不到入口或建失败时写一行带入口名与返回值的 ERROR */
static HRESULT
make_vs(ID3D11Device *dev, const char *entry, ID3D11VertexShader **out)
{
   const struct bench_shader_entry *e = find_shader(entry);
   HRESULT hr;

   if (e == NULL) {
      printf("ERROR api=" BENCH_API " call=find_shader entry=%s\n", entry);
      return E_FAIL;
   }
   hr = dev->lpVtbl->CreateVertexShader(dev, e->bytes, (SIZE_T)e->size, NULL, out);
   if (FAILED(hr))
      printf("ERROR api=" BENCH_API " call=CreateVertexShader entry=%s hr=0x%08lx\n", entry, (unsigned long)hr);
   return hr;
}

/* 同上，像素着色器 */
static HRESULT
make_ps(ID3D11Device *dev, const char *entry, ID3D11PixelShader **out)
{
   const struct bench_shader_entry *e = find_shader(entry);
   HRESULT hr;

   if (e == NULL) {
      printf("ERROR api=" BENCH_API " call=find_shader entry=%s\n", entry);
      return E_FAIL;
   }
   hr = dev->lpVtbl->CreatePixelShader(dev, e->bytes, (SIZE_T)e->size, NULL, out);
   if (FAILED(hr))
      printf("ERROR api=" BENCH_API " call=CreatePixelShader entry=%s hr=0x%08lx\n", entry, (unsigned long)hr);
   return hr;
}

/* ---- 资源创建 ------------------------------------------------------------------------ */

/* 建渲染目标、读回纹理、纹理与采样器、常量缓冲、管线状态、着色器、查询与 draws 的
   顶点缓冲。失败时写出调用名与返回值，返回 0 */
static int
setup(struct bench_dev *b)
{
   ID3D11Device *dev = b->dev;
   ID3D11DeviceContext *ctx = b->ctx;
   D3D11_TEXTURE2D_DESC td;
   D3D11_BUFFER_DESC bd;
   D3D11_SUBRESOURCE_DATA sd;
   D3D11_SAMPLER_DESC smd;
   D3D11_BLEND_DESC bl;
   D3D11_RASTERIZER_DESC rd;
   D3D11_DEPTH_STENCIL_DESC dsd;
   D3D11_QUERY_DESC qd;
   D3D11_INPUT_ELEMENT_DESC el;
   D3D11_VIEWPORT vp;
   const struct bench_shader_entry *eq;
   unsigned char *texels = NULL;
   float *quads = NULL;
   float alu[4];
   unsigned x;
   unsigned y;
   unsigned i;
   HRESULT hr;

   /* 渲染目标与读回纹理：同格式、同尺寸，读回时只做一次 CopyResource */
   memset(&td, 0, sizeof(td));
   td.Width = BENCH_W;
   td.Height = BENCH_H;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = D3D11_BIND_RENDER_TARGET;
   CHECK_HR(hr, dev->lpVtbl->CreateTexture2D(dev, &td, NULL, &b->rt));
   CHECK_HR(hr, dev->lpVtbl->CreateRenderTargetView(dev, (ID3D11Resource *)b->rt, NULL, &b->rtv));
   td.Usage = D3D11_USAGE_STAGING;
   td.BindFlags = 0;
   td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
   CHECK_HR(hr, dev->lpVtbl->CreateTexture2D(dev, &td, NULL, &b->staging));

   /* tex 的纹理：内容按 bench_texel 填，四个程序填出的字节相同 */
   texels = malloc((size_t)TEX_SIZE * (size_t)TEX_SIZE * 4u);
   if (texels == NULL) {
      printf("ERROR api=" BENCH_API " call=malloc bytes=%llu\n",
             (unsigned long long)((size_t)TEX_SIZE * (size_t)TEX_SIZE * 4u));
      goto fail;
   }
   for (y = 0; y < TEX_SIZE; y++) {
      for (x = 0; x < TEX_SIZE; x++)
         bench_texel((int)x, (int)y, texels + ((size_t)y * TEX_SIZE + x) * 4u);
   }
   memset(&td, 0, sizeof(td));
   td.Width = TEX_SIZE;
   td.Height = TEX_SIZE;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_IMMUTABLE;
   td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
   memset(&sd, 0, sizeof(sd));
   sd.pSysMem = texels;
   sd.SysMemPitch = TEX_SIZE * 4;
   CHECK_HR(hr, dev->lpVtbl->CreateTexture2D(dev, &td, &sd, &b->tex));
   CHECK_HR(hr, dev->lpVtbl->CreateShaderResourceView(dev, (ID3D11Resource *)b->tex, NULL, &b->tex_srv));
   free(texels);
   texels = NULL;

   /* 采样器：双线性、重复寻址、只取第 0 级（场景定义要求不混级） */
   memset(&smd, 0, sizeof(smd));
   smd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
   smd.AddressU = D3D11_TEXTURE_ADDRESS_WRAP;
   smd.AddressV = D3D11_TEXTURE_ADDRESS_WRAP;
   smd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
   smd.MaxAnisotropy = 1;
   smd.ComparisonFunc = D3D11_COMPARISON_NEVER;
   smd.MinLOD = 0.0f;
   smd.MaxLOD = 0.0f;
   CHECK_HR(hr, dev->lpVtbl->CreateSamplerState(dev, &smd, &b->samp));

   /* 常量缓冲：b0 每次绘制写 16 字节，b1 固定为 a = 1、b = 0 */
   memset(&bd, 0, sizeof(bd));
   bd.ByteWidth = 16;
   bd.Usage = D3D11_USAGE_DYNAMIC;
   bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
   bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
   CHECK_HR(hr, dev->lpVtbl->CreateBuffer(dev, &bd, NULL, &b->cb_draw));
   alu[0] = 1.0f;
   alu[1] = 0.0f;
   alu[2] = 0.0f;
   alu[3] = 0.0f;
   bd.Usage = D3D11_USAGE_DEFAULT;
   bd.CPUAccessFlags = 0;
   memset(&sd, 0, sizeof(sd));
   sd.pSysMem = alu;
   CHECK_HR(hr, dev->lpVtbl->CreateBuffer(dev, &bd, &sd, &b->cb_alu));

   /* draws 的方块顶点：第 i 个方块按三角带画四个顶点，依次是 (x,y)、(x+8,y)、
      (x,y+8)、(x+8,y+8) 像素，位置由 bench_draw_origin 算。一次填进不可变缓冲，
      第 i 次绘制用起始顶点序号 4i 取自己那四个 */
   quads = malloc((size_t)DRAWS_COUNT * 4u * 2u * sizeof(float));
   if (quads == NULL) {
      printf("ERROR api=" BENCH_API " call=malloc bytes=%llu\n",
             (unsigned long long)((size_t)DRAWS_COUNT * 4u * 2u * sizeof(float)));
      goto fail;
   }
   for (i = 0; i < DRAWS_COUNT; i++) {
      int ox;
      int oy;
      float *q = quads + (size_t)i * 8u;

      bench_draw_origin(i, &ox, &oy);
      q[0] = (float)ox;
      q[1] = (float)oy;
      q[2] = (float)(ox + DRAWS_CELL);
      q[3] = (float)oy;
      q[4] = (float)ox;
      q[5] = (float)(oy + DRAWS_CELL);
      q[6] = (float)(ox + DRAWS_CELL);
      q[7] = (float)(oy + DRAWS_CELL);
   }
   memset(&bd, 0, sizeof(bd));
   bd.ByteWidth = (UINT)((size_t)DRAWS_COUNT * 4u * 2u * sizeof(float));
   bd.Usage = D3D11_USAGE_IMMUTABLE;
   bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
   memset(&sd, 0, sizeof(sd));
   sd.pSysMem = quads;
   CHECK_HR(hr, dev->lpVtbl->CreateBuffer(dev, &bd, &sd, &b->vb_draws));
   free(quads);
   quads = NULL;

   /* 混合状态：fill 要 SrcAlpha/InvSrcAlpha（颜色）与 One/InvSrcAlpha（透明度），
      其余场景不混合 */
   memset(&bl, 0, sizeof(bl));
   bl.RenderTarget[0].BlendEnable = TRUE;
   bl.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
   bl.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
   bl.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
   bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
   bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
   bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
   bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
   CHECK_HR(hr, dev->lpVtbl->CreateBlendState(dev, &bl, &b->blend_fill));
   memset(&bl, 0, sizeof(bl));
   bl.RenderTarget[0].BlendEnable = FALSE;
   bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
   CHECK_HR(hr, dev->lpVtbl->CreateBlendState(dev, &bl, &b->blend_opaque));

   /* 光栅化：两个面都画。场景只量填充与顶点吞吐，三角形的环绕方向不是被测内容 */
   memset(&rd, 0, sizeof(rd));
   rd.FillMode = D3D11_FILL_SOLID;
   rd.CullMode = D3D11_CULL_NONE;
   rd.DepthClipEnable = TRUE;
   CHECK_HR(hr, dev->lpVtbl->CreateRasterizerState(dev, &rd, &b->rast));

   /* 深度测试关掉：五个场景都是二维覆盖，不建深度缓冲，也不让默认状态去做深度比较 */
   memset(&dsd, 0, sizeof(dsd));
   dsd.DepthEnable = FALSE;
   dsd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
   dsd.DepthFunc = D3D11_COMPARISON_ALWAYS;
   dsd.StencilEnable = FALSE;
   CHECK_HR(hr, dev->lpVtbl->CreateDepthStencilState(dev, &dsd, &b->depth_off));

   /* 着色器：入口名取自 bench_dxbc.h 的表 */
   hr = make_vs(dev, "vs_full", &b->vs_full);
   if (FAILED(hr))
      goto fail;
   hr = make_vs(dev, "vs_geom", &b->vs_geom);
   if (FAILED(hr))
      goto fail;
   hr = make_vs(dev, "vs_quad", &b->vs_quad);
   if (FAILED(hr))
      goto fail;
   hr = make_ps(dev, "ps_const", &b->ps_const);
   if (FAILED(hr))
      goto fail;
   hr = make_ps(dev, "ps_tex", &b->ps_tex);
   if (FAILED(hr))
      goto fail;
   hr = make_ps(dev, "ps_alu", &b->ps_alu);
   if (FAILED(hr))
      goto fail;
   hr = make_ps(dev, "ps_green", &b->ps_green);
   if (FAILED(hr))
      goto fail;
   hr = make_ps(dev, "ps_color", &b->ps_color);
   if (FAILED(hr))
      goto fail;
   eq = find_shader("vs_quad");
   if (eq == NULL) {
      printf("ERROR api=" BENCH_API " call=find_shader entry=vs_quad\n");
      goto fail;
   }
   memset(&el, 0, sizeof(el));
   el.SemanticName = "POSITION";
   el.Format = DXGI_FORMAT_R32G32_FLOAT;
   el.InputSlotClass = D3D11_INPUT_PER_VERTEX_DATA;
   CHECK_HR(hr, dev->lpVtbl->CreateInputLayout(dev, &el, 1, eq->bytes, (SIZE_T)eq->size, &b->il_quad));

   /* 查询：一对时间戳加一个 DISJOINT；没有时间戳时另用一个 EVENT 等到完成 */
   memset(&qd, 0, sizeof(qd));
   qd.Query = D3D11_QUERY_TIMESTAMP_DISJOINT;
   CHECK_HR(hr, dev->lpVtbl->CreateQuery(dev, &qd, &b->q_dis));
   qd.Query = D3D11_QUERY_TIMESTAMP;
   CHECK_HR(hr, dev->lpVtbl->CreateQuery(dev, &qd, &b->q_t0));
   CHECK_HR(hr, dev->lpVtbl->CreateQuery(dev, &qd, &b->q_t1));
   qd.Query = D3D11_QUERY_EVENT;
   CHECK_HR(hr, dev->lpVtbl->CreateQuery(dev, &qd, &b->q_ev));

   memset(&vp, 0, sizeof(vp));
   vp.Width = BENCH_W;
   vp.Height = BENCH_H;
   vp.MinDepth = 0.0f;
   vp.MaxDepth = 1.0f;
   ctx->lpVtbl->RSSetViewports(ctx, 1, &vp);

   return 1;

fail:
   free(texels);
   free(quads);
   return 0;
}

/* ---- 提交 ---------------------------------------------------------------------------- */

/* 按场景设好管线状态并清渲染目标。状态都在计时区间之外设好；清屏也在时间戳之前 */
static void
scene_bind(struct bench_dev *b, int scene)
{
   ID3D11DeviceContext *ctx = b->ctx;
   ID3D11RenderTargetView *rtv = b->rtv;
   ID3D11ShaderResourceView *no_srv = NULL;
   ID3D11Buffer *no_cb[2] = { NULL, NULL };
   ID3D11Buffer *vb = b->vb_draws;
   const float clear[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
   UINT stride = 2 * sizeof(float);
   UINT offset = 0;

   /* 上一个场景的纹理与常量缓冲不留给下一个场景：两者都按场景绑 */
   ctx->lpVtbl->PSSetShaderResources(ctx, 0, 1, &no_srv);
   ctx->lpVtbl->PSSetConstantBuffers(ctx, 0, 2, no_cb);
   ctx->lpVtbl->OMSetDepthStencilState(ctx, b->depth_off, 0);
   ctx->lpVtbl->OMSetRenderTargets(ctx, 1, &rtv, NULL);
   ctx->lpVtbl->OMSetBlendState(ctx, scene == BENCH_SCENE_FILL ? b->blend_fill : b->blend_opaque, NULL,
                                0xffffffffu);
   ctx->lpVtbl->RSSetState(ctx, b->rast);
   ctx->lpVtbl->ClearRenderTargetView(ctx, rtv, clear);

   switch (scene) {
   case BENCH_SCENE_FILL:
      ctx->lpVtbl->IASetInputLayout(ctx, NULL);
      ctx->lpVtbl->IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      ctx->lpVtbl->VSSetShader(ctx, b->vs_full, NULL, 0);
      ctx->lpVtbl->PSSetShader(ctx, b->ps_const, NULL, 0);
      break;
   case BENCH_SCENE_TEX:
      ctx->lpVtbl->IASetInputLayout(ctx, NULL);
      ctx->lpVtbl->IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      ctx->lpVtbl->VSSetShader(ctx, b->vs_full, NULL, 0);
      ctx->lpVtbl->PSSetShader(ctx, b->ps_tex, NULL, 0);
      ctx->lpVtbl->PSSetShaderResources(ctx, 0, 1, &b->tex_srv);
      ctx->lpVtbl->PSSetSamplers(ctx, 0, 1, &b->samp);
      break;
   case BENCH_SCENE_ALU:
      ctx->lpVtbl->IASetInputLayout(ctx, NULL);
      ctx->lpVtbl->IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      ctx->lpVtbl->VSSetShader(ctx, b->vs_full, NULL, 0);
      ctx->lpVtbl->PSSetShader(ctx, b->ps_alu, NULL, 0);
      ctx->lpVtbl->PSSetConstantBuffers(ctx, 1, 1, &b->cb_alu);
      break;
   case BENCH_SCENE_GEOM:
      ctx->lpVtbl->IASetInputLayout(ctx, NULL);
      ctx->lpVtbl->IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      ctx->lpVtbl->VSSetShader(ctx, b->vs_geom, NULL, 0);
      ctx->lpVtbl->PSSetShader(ctx, b->ps_green, NULL, 0);
      break;
   default: /* BENCH_SCENE_DRAWS */
      ctx->lpVtbl->IASetInputLayout(ctx, b->il_quad);
      ctx->lpVtbl->IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
      ctx->lpVtbl->IASetVertexBuffers(ctx, 0, 1, &vb, &stride, &offset);
      ctx->lpVtbl->VSSetShader(ctx, b->vs_quad, NULL, 0);
      ctx->lpVtbl->PSSetShader(ctx, b->ps_color, NULL, 0);
      ctx->lpVtbl->PSSetConstantBuffers(ctx, 0, 1, &b->cb_draw);
      break;
   }
}

/* 发出这个场景的绘制：前四个场景每次提交画 k 遍，draws 固定 20,000 次。
   返回 S_OK；失败时把调用名写进 *call 并返回返回值 */
static HRESULT
scene_draw(struct bench_dev *b, int scene, unsigned k, const char **call)
{
   ID3D11DeviceContext *ctx = b->ctx;
   unsigned n;
   unsigned i;

   switch (scene) {
   case BENCH_SCENE_FILL:
   case BENCH_SCENE_TEX:
   case BENCH_SCENE_ALU:
      for (n = 0; n < k; n++)
         ctx->lpVtbl->Draw(ctx, 3, 0);
      break;
   case BENCH_SCENE_GEOM:
      for (n = 0; n < k; n++)
         ctx->lpVtbl->Draw(ctx, (UINT)GEOM_TRIS * 3u, 0);
      break;
   default: /* BENCH_SCENE_DRAWS */
      for (i = 0; i < DRAWS_COUNT; i++) {
         D3D11_MAPPED_SUBRESOURCE m;
         float color[4];
         HRESULT hr;

         bench_draw_color_f(i, color);
         hr = ctx->lpVtbl->Map(ctx, (ID3D11Resource *)b->cb_draw, 0, D3D11_MAP_WRITE_DISCARD, 0, &m);
         if (FAILED(hr)) {
            *call = "Map";
            return hr;
         }
         memcpy(m.pData, color, sizeof(color));
         ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)b->cb_draw, 0);
         /* 第 i 个方块的四个顶点从 4i 开始 */
         ctx->lpVtbl->Draw(ctx, 4, 4 * i);
      }
      break;
   }
   return S_OK;
}

/* 一次提交：设状态、清屏、首尾时间戳、绘制、等到完成。want_ts 为 0 时不用时间戳，
   改用一个 EVENT 查询等到完成 */
static void
submit_once(struct bench_dev *b, int scene, unsigned k, int want_ts, struct sample *s)
{
   ID3D11DeviceContext *ctx = b->ctx;
   D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dis;
   UINT64 t0 = 0;
   UINT64 t1 = 0;
   HRESULT hr;
   double c0;

   memset(s, 0, sizeof(*s));
   s->api_ok = 1;
   memset(&dis, 0, sizeof(dis));

   scene_bind(b, scene);

   if (want_ts) {
      ctx->lpVtbl->Begin(ctx, (ID3D11Asynchronous *)b->q_dis);
      ctx->lpVtbl->Begin(ctx, (ID3D11Asynchronous *)b->q_t0);
      ctx->lpVtbl->End(ctx, (ID3D11Asynchronous *)b->q_t0);
   } else {
      ctx->lpVtbl->Begin(ctx, (ID3D11Asynchronous *)b->q_ev);
   }

   c0 = now_ms();
   hr = scene_draw(b, scene, k, &s->fail_call);
   if (hr != S_OK) {
      s->api_ok = 0;
      snprintf(s->fail_status, sizeof(s->fail_status), "hr=0x%08lx", (unsigned long)hr);
   }

   if (want_ts) {
      ctx->lpVtbl->Begin(ctx, (ID3D11Asynchronous *)b->q_t1);
      ctx->lpVtbl->End(ctx, (ID3D11Asynchronous *)b->q_t1);
      ctx->lpVtbl->End(ctx, (ID3D11Asynchronous *)b->q_dis);
   } else {
      ctx->lpVtbl->End(ctx, (ID3D11Asynchronous *)b->q_ev);
   }

   /* 等到这一段命令完成：CPU 时间按设计从第一次绘制前算到这一刻。绘制中途失败时
      也要等，避免下一段测量与本段的命令串在一起 */
   if (want_ts)
      hr = query_wait(ctx, b->q_dis, &dis, (UINT)sizeof(dis));
   else
      hr = query_wait(ctx, b->q_ev, NULL, 0);
   s->cpu_ms = now_ms() - c0;
   if (hr != S_OK && s->api_ok) {
      s->api_ok = 0;
      s->fail_call = "GetData";
      snprintf(s->fail_status, sizeof(s->fail_status), "timeout %.0f ms", QUERY_WAIT_MS);
      return;
   }
   if (!s->api_ok)
      return;

   if (!want_ts)
      return;

   s->freq = dis.Frequency;
   s->disjoint = dis.Disjoint ? 1 : 0;
   if (dis.Disjoint || dis.Frequency == 0) {
      /* 这一段时间戳作废，调用方重测或改用 CPU 时间 */
      s->gpu_ok = 0;
      return;
   }
   hr = query_wait(ctx, b->q_t0, &t0, (UINT)sizeof(t0));
   if (hr == S_OK)
      hr = query_wait(ctx, b->q_t1, &t1, (UINT)sizeof(t1));
   s->query_hr = hr;
   if (hr != S_OK || t1 < t0) {
      s->gpu_ok = 0;
      return;
   }
   s->gpu_ms = (double)(t1 - t0) * 1000.0 / (double)dis.Frequency;
   s->gpu_ok = 1;
}

/* ---- 读数与核对 ---------------------------------------------------------------------- */

/* 场景的读数：单位见 bench_common.h 的场景表。seconds 为一段提交的秒数 */
static double
scene_value(int scene, unsigned k, double seconds)
{
   if (!(seconds > 0.0))
      return 0.0;
   switch (scene) {
   case BENCH_SCENE_FILL:
      return (double)k * BENCH_W * BENCH_H / 1e9 / seconds;
   case BENCH_SCENE_TEX:
      return (double)k * BENCH_W * BENCH_H * 4.0 / 1e9 / seconds;
   case BENCH_SCENE_ALU:
      return (double)k * BENCH_W * BENCH_H * 2048.0 / 1e9 / seconds;
   case BENCH_SCENE_GEOM:
      return (double)k * (double)GEOM_TRIS / 1e6 / seconds;
   default: /* BENCH_SCENE_DRAWS */
      return (double)DRAWS_COUNT / 1e3 / seconds;
   }
}

static const char *
scene_unit(int scene)
{
   switch (scene) {
   case BENCH_SCENE_FILL:
      return "Gpix/s";
   case BENCH_SCENE_TEX:
      return "Gtexel/s";
   case BENCH_SCENE_ALU:
      return "GFLOPS";
   case BENCH_SCENE_GEOM:
      return "Mtri/s";
   default:
      return "kdraws/s";
   }
}

/* 读回一个像素：从映射好的 STAGING 纹理里按行距取 4 字节 */
struct readback {
   const unsigned char *base;
   UINT pitch;
};

static int
readback_pixel(void *p, int x, int y, unsigned char out[4])
{
   struct readback *r = p;

   if (x < 0 || x >= BENCH_W || y < 0 || y >= BENCH_H)
      return 1;
   memcpy(out, r->base + (size_t)y * r->pitch + (size_t)x * 4u, 4);
   return 0;
}

/* 读回渲染目标并按场景表核对：0 = 通过，1 = 不符，2 = 表在当前 K 下不适用，
   -1 = 读回本身失败（原因写进 *hr） */
static int
readback_check(struct bench_dev *b, int scene, unsigned k, struct bench_fail *bad, HRESULT *hr)
{
   ID3D11DeviceContext *ctx = b->ctx;
   D3D11_MAPPED_SUBRESOURCE m;
   struct readback r;
   int rc;

   ctx->lpVtbl->CopyResource(ctx, (ID3D11Resource *)b->staging, (ID3D11Resource *)b->rt);
   *hr = ctx->lpVtbl->Map(ctx, (ID3D11Resource *)b->staging, 0, D3D11_MAP_READ, 0, &m);
   if (FAILED(*hr))
      return -1;
   r.base = m.pData;
   r.pitch = m.RowPitch;
   rc = bench_check(scene, k, readback_pixel, &r, bad);
   ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)b->staging, 0);
   return rc;
}

/* 正式测 reps 次：时间戳作废的那一次重测，连续三次作废时这个场景改用 CPU 时间并
   从头重测（写明原因）。返回收集到的次数；失败时写 FAILED 行并返回 0 */
static unsigned
measure_reps(struct bench_dev *b, int scene, unsigned k, unsigned reps, int *use_gpu, double *gpu_ms,
             double *cpu_ms)
{
   const char *name = bench_scene_name(scene);
   unsigned n = 0;
   int streak = 0;
   int attempts;
   HRESULT query_hr = S_OK; /* 放弃时写最后一次查询的返回码 */
   const int limit = (int)reps * 4 + 8;

   for (attempts = 0; n < reps && attempts < limit; attempts++) {
      struct sample s;

      submit_once(b, scene, k, *use_gpu, &s);
      query_hr = s.query_hr;
      if (!s.api_ok) {
         bench_print_error(BENCH_API, name, s.fail_call != NULL ? s.fail_call : "Draw", s.fail_status);
         return 0;
      }
      if (!*use_gpu) {
         gpu_ms[n] = 0.0;
         cpu_ms[n] = s.cpu_ms;
         n++;
      } else if (s.gpu_ok) {
         gpu_ms[n] = s.gpu_ms;
         cpu_ms[n] = s.cpu_ms;
         n++;
         streak = 0;
      } else if (++streak >= 3) {
         /* 连续三次的时间戳都作废：这个场景改用 CPU 时间，前面的几次一起重测 */
         printf("NOTE api=" BENCH_API " scene=%s timer=cpu reason=D3D11_QUERY_TIMESTAMP_DISJOINT"
                " Disjoint=%d Frequency=%llu\n",
                name, s.disjoint, (unsigned long long)s.freq);
         *use_gpu = 0;
         streak = 0;
         n = 0;
      }
   }
   if (n < reps) {
      printf("BENCH api=" BENCH_API " scene=%s FAILED timestamp_query attempts=%d hr=0x%08lx\n", name,
             attempts, (unsigned long)query_hr);
      return 0;
   }
   return n;
}

/* 跑一个场景：试跑定 K、正式测、读回核对、打结果行。返回 1 = 通过 */
static int
run_scene(struct bench_dev *b, int scene, const struct bench_args *a, int *use_gpu)
{
   const char *name = bench_scene_name(scene);
   struct bench_fail bad;
   double values[BENCH_MAX_REPS];
   double gpu_ms[BENCH_MAX_REPS];
   double cpu_ms[BENCH_MAX_REPS];
   double value = 0.0;
   double spread = 0.0;
   double gpu_med = 0.0;
   double cpu_med = 0.0;
   double dummy = 0.0;
   unsigned k = 1;
   unsigned n;
   unsigned i;
   int rc;
   HRESULT hr;

   /* 试跑一次定 K：draws 固定 20,000 次绘制，不校准。试跑的时间戳不可用时按 CPU
      时间换算，只影响 K 的大小，不影响读数 */
   if (scene != BENCH_SCENE_DRAWS) {
      struct sample s;

      submit_once(b, scene, 1, *use_gpu, &s);
      if (!s.api_ok) {
         bench_print_error(BENCH_API, name, s.fail_call != NULL ? s.fail_call : "Draw", s.fail_status);
         return 0;
      }
      k = bench_calibrate_k(s.gpu_ok ? s.gpu_ms : s.cpu_ms, (double)a->target_ms);
      if (k < bench_scene_min_k(scene))
         k = bench_scene_min_k(scene);
      if (k < 1)
         k = 1;
   }

   n = measure_reps(b, scene, k, a->reps, use_gpu, gpu_ms, cpu_ms);
   if (n == 0)
      return 0;

   /* draws 的读数是 CPU 秒；其余四个用 GPU 秒（没有时间戳时用 CPU 秒） */
   for (i = 0; i < n; i++) {
      const double ms = (scene == BENCH_SCENE_DRAWS || !*use_gpu) ? cpu_ms[i] : gpu_ms[i];
      values[i] = scene_value(scene, k, ms / 1000.0);
   }
   bench_median_spread(values, (int)n, &value, &spread);
   bench_median_spread(gpu_ms, (int)n, &gpu_med, &dummy);
   if (!*use_gpu)
      gpu_med = 0.0;
   bench_median_spread(cpu_ms, (int)n, &cpu_med, &dummy);

   rc = readback_check(b, scene, k, &bad, &hr);
   if (rc < 0) {
      printf("BENCH api=" BENCH_API " scene=%s FAILED Map hr=0x%08lx\n", name, (unsigned long)hr);
      return 0;
   }
   if (rc == 2) {
      /* 核对表在这个 K 下不成立：按 bench_common.h 的约定按通过处理，写明原因 */
      printf("NOTE api=" BENCH_API " scene=%s check skipped k=%u below table minimum %u\n", name, k,
             bench_scene_min_k(scene));
   }
   if (rc == 1) {
      bench_print_fail(BENCH_API, name, value, scene_unit(scene), gpu_med, cpu_med, k, n, spread, bad.x, bad.y,
                       bad.got, bad.want);
      return 0;
   }
   bench_print_scene(BENCH_API, name, value, scene_unit(scene), gpu_med, cpu_med, k, n, spread);
   return 1;
}

/* ---- 主程序 -------------------------------------------------------------------------- */

int
main(int argc, char **argv)
{
   struct bench_args a;
   struct adapter_info infos[ADPICK_MAX_ADAPTERS];
   IDXGIFactory1 *factory = NULL;
   IDXGIFactory4 *factory4 = NULL;
   IDXGIAdapter1 *warp_ad = NULL;
   ID3D11Device *dev = NULL;
   ID3D11DeviceContext *ctx = NULL;
   struct bench_dev b;
   D3D_FEATURE_LEVEL want = D3D_FEATURE_LEVEL_11_0;
   D3D_FEATURE_LEVEL got = 0;
   char device_name[512] = "";
   unsigned vendor_id = 0;
   unsigned device_id = 0;
   unsigned luid_high = 0;
   unsigned luid_low = 0;
   int sel = -1;
   int n_adapters = 0;
   int use_gpu = 1;
   int pick_path;
   unsigned pass = 0;
   unsigned fail = 0;
   unsigned scene;
   HRESULT hr;
   int i;

   if (bench_parse_args(argc, argv, &a) != 0)
      return BENCH_EXIT_USAGE;
   if (a.help) {
      bench_usage(argv[0], " [-a <index>] [-luid <high>:<low>] [-warp]");
      return BENCH_EXIT_OK;
   }

   memset(&b, 0, sizeof(b));
   for (i = 0; i < ADPICK_MAX_ADAPTERS; i++)
      memset(&infos[i], 0, sizeof(infos[i]));

   /* DXGI 枚举。缺省选法要查适配器类型位，先把 gdi32 的三个入口取到手 */
   hr = CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&factory);
   if (FAILED(hr)) {
      printf("ERROR api=" BENCH_API " call=CreateDXGIFactory1 hr=0x%08lx\n", (unsigned long)hr);
      return BENCH_EXIT_SETUP;
   }
   for (i = 0; i < ADPICK_MAX_ADAPTERS; i++) {
      IDXGIAdapter1 *ad = NULL;

      if (factory->lpVtbl->EnumAdapters1(factory, (UINT)i, &ad) != S_OK || ad == NULL)
         break;
      infos[n_adapters].ad = ad;
      ad->lpVtbl->GetDesc1(ad, &infos[n_adapters].desc);
      desc_to_utf8(infos[n_adapters].desc.Description, infos[n_adapters].name, sizeof(infos[n_adapters].name));
      n_adapters++;
   }

   pick_path = !a.warp && !a.have_luid && a.adapter == BENCH_UNSET;
   if (pick_path) {
      if (!kmt_load())
         printf("NOTE api=" BENCH_API " adapter type query unavailable: gdi32.dll entry, GetLastError=%lu\n",
                (unsigned long)g_kmt.error);
      for (i = 0; i < n_adapters; i++) {
         if (g_kmt.open_adapter == NULL)
            break;
         infos[i].type_status = pick_adapter_type(infos[i].desc.AdapterLuid, &infos[i].type_bits);
         infos[i].type_ok = infos[i].type_status == 0;
      }
      sel = pick_select_adapter(infos, n_adapters);
      if (sel < 0) {
         printf("ERROR api=" BENCH_API " no adapter selected (%d listed): no adapter matches the RK3588 rules"
                " (adapter type, name, vendor)\n",
                n_adapters);
         return BENCH_EXIT_NO_ADAPTER;
      }
      desc_to_utf8(infos[sel].desc.Description, device_name, sizeof(device_name));
      vendor_id = infos[sel].desc.VendorId;
      device_id = infos[sel].desc.DeviceId;
      luid_high = (unsigned)infos[sel].desc.AdapterLuid.HighPart;
      luid_low = (unsigned)infos[sel].desc.AdapterLuid.LowPart;
   } else if (!a.warp && a.have_luid) {
      for (i = 0; i < n_adapters; i++) {
         const LUID l = infos[i].desc.AdapterLuid;

         if ((((uint64_t)(uint32_t)l.HighPart << 32) | (uint64_t)(uint32_t)l.LowPart) == a.luid) {
            sel = i;
            break;
         }
      }
      if (sel < 0) {
         printf("ERROR api=" BENCH_API " no adapter with luid=%08x:%08x (%d listed)\n", (unsigned)(a.luid >> 32),
                (unsigned)(a.luid & 0xffffffffu), n_adapters);
         return BENCH_EXIT_NO_ADAPTER;
      }
      desc_to_utf8(infos[sel].desc.Description, device_name, sizeof(device_name));
      vendor_id = infos[sel].desc.VendorId;
      device_id = infos[sel].desc.DeviceId;
      luid_high = (unsigned)infos[sel].desc.AdapterLuid.HighPart;
      luid_low = (unsigned)infos[sel].desc.AdapterLuid.LowPart;
   } else if (!a.warp && a.adapter != BENCH_UNSET) {
      if (a.adapter >= (unsigned)n_adapters) {
         printf("ERROR api=" BENCH_API " -a %u is out of range (adapters=%d)\n", a.adapter, n_adapters);
         return BENCH_EXIT_USAGE;
      }
      sel = (int)a.adapter;
      desc_to_utf8(infos[sel].desc.Description, device_name, sizeof(device_name));
      vendor_id = infos[sel].desc.VendorId;
      device_id = infos[sel].desc.DeviceId;
      luid_high = (unsigned)infos[sel].desc.AdapterLuid.HighPart;
      luid_low = (unsigned)infos[sel].desc.AdapterLuid.LowPart;
   } else {
      /* -warp：WARP 不在 EnumAdapters1 的表里，经 IDXGIFactory4 取它的说明与 LUID */
      DXGI_ADAPTER_DESC1 wd;

      hr = factory->lpVtbl->QueryInterface(factory, &IID_IDXGIFactory4, (void **)&factory4);
      memset(&wd, 0, sizeof(wd));
      if (SUCCEEDED(hr) && factory4 != NULL)
         hr = factory4->lpVtbl->EnumWarpAdapter(factory4, &IID_IDXGIAdapter1, (void **)&warp_ad);
      if (FAILED(hr) || warp_ad == NULL) {
         printf("ERROR api=" BENCH_API " call=EnumWarpAdapter hr=0x%08lx\n", (unsigned long)hr);
         return BENCH_EXIT_NO_ADAPTER;
      }
      warp_ad->lpVtbl->GetDesc1(warp_ad, &wd);
      desc_to_utf8(wd.Description, device_name, sizeof(device_name));
      vendor_id = wd.VendorId;
      device_id = wd.DeviceId;
      luid_high = (unsigned)wd.AdapterLuid.HighPart;
      luid_low = (unsigned)wd.AdapterLuid.LowPart;
   }

   /* 建设备：指定适配器时驱动类型必须是 UNKNOWN；-warp 交给运行时的 WARP */
   if (a.warp) {
      hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_WARP, NULL, 0, &want, 1, D3D11_SDK_VERSION, &dev, &got, &ctx);
   } else {
      hr = D3D11CreateDevice((IDXGIAdapter *)infos[sel].ad, D3D_DRIVER_TYPE_UNKNOWN, NULL, 0, &want, 1,
                             D3D11_SDK_VERSION, &dev, &got, &ctx);
   }
   if (FAILED(hr) || dev == NULL || ctx == NULL) {
      printf("ERROR api=" BENCH_API " call=D3D11CreateDevice feature_level=11_0 adapter=\"%s\" hr=0x%08lx\n",
             device_name, (unsigned long)hr);
      return BENCH_EXIT_SETUP;
   }
   b.dev = dev;
   b.ctx = ctx;
   if (!setup(&b)) {
      printf("ERROR api=" BENCH_API " setup failed, adapter=\"%s\"\n", device_name);
      return BENCH_EXIT_SETUP;
   }

   /* 时间戳是否可用：试跑一次 fill。作废时整个程序按 CPU 时间，原因写在下一行 */
   {
      struct sample s;

      submit_once(&b, BENCH_SCENE_FILL, 1, 1, &s);
      use_gpu = s.api_ok && s.gpu_ok;
      bench_print_info(BENCH_API, device_name, vendor_id, device_id, use_gpu);
      if (!use_gpu) {
         printf("NOTE api=" BENCH_API " timer=cpu reason=D3D11_QUERY_TIMESTAMP_DISJOINT Disjoint=%d Frequency=%llu"
                " api_ok=%d\n",
                s.disjoint, (unsigned long long)s.freq, s.api_ok);
      }
   }
   printf("BENCH-ADAPTER index=%d luid=%08x:%08x via=%s\n", a.warp ? -1 : sel, luid_high, luid_low,
          a.warp ? "warp" : pick_path ? "pick" : a.have_luid ? "luid" : "index");

   for (scene = 0; scene < BENCH_SCENE_COUNT; scene++) {
      if ((a.scenes & BENCH_SCENE_BIT(scene)) == 0)
         continue;
      if (run_scene(&b, (int)scene, &a, &use_gpu))
         pass++;
      else
         fail++;
   }

   bench_print_summary(pass, fail, BENCH_API, device_name);
   return fail != 0 ? BENCH_EXIT_FAIL : BENCH_EXIT_OK;
}
