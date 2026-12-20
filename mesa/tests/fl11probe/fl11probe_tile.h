/* gpu-win/mesa/tests/fl11probe/fl11probe_tile.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * fl11probe 的 -tile 子测试（文档号 D11-VAL-PFL）：
 * 文档：D11-VAL-PFL
 *   tile_caps          打印平铺档、各格式的 TILED 位、纹理与缓冲的 GetResourceTiling 结果；
 *   tile_map_tex2d     512×512 R8G8B8A8_UNORM，前 4 个平铺块只映射 3 块，UpdateTiles 写固定图样，
 *                      计算着色器经 SRV 读已映射的范围；
 *   tile_map_buf       平铺缓冲：计算着色器经 UAV 写、再经 SRV 读进输出缓冲；
 *   tile_copy_tiles    平铺缓冲与线性缓冲双向 CopyTiles，读回线性缓冲并经 SRV 读回平铺缓冲；
 *   tile_copy_mappings 资源 A 映射后 CopyTileMappings 到 B，经 A 与经 B 各读一遍；
 *   tile_alias         同一池块映射到两处，REUSE_SINGLE_TILE 把一片资源块映到同一池块，读回四块；
 *   tile_resize        池增长后映射新块、缩小后原映射仍可读、再增长，三个阶段各读一遍；
 *   tile_mips          512×512 十级 mip 的平铺纹理全部映射后 GenerateMips，逐级读回；
 *   tile_msaa4x        4 个采样的平铺渲染目标画三角形后解析到单采样目标，读回；
 *   tile_rt_uav        平铺渲染目标画、改映射、再画，UAV 写同一资源，读回整张；
 *   tile_barrier       经 A 写、TiledResourceBarrier、经 B 读同一池块，读回 A 与 B。
 * 本文件由 fl11probe.c 在框架的公共函数之后包含，直接使用框架的判据行、设备创建、编译、
 * 建资源、读回与比对函数，以及 fl11probe_opt.h 留下的资源辅助。
 *
 * 全部离屏，不建窗口。平铺档为 0 的设备（驱动还没有接上平铺资源，或软件屏）整组记 SKIP：
 * 这时运行时不会把 TiledResourcesTier 报给应用，建平铺资源也没有意义。参照侧为 0 时只在
 * 本项目设备上运行：本文件的判据都以 CPU 期望值为准，参照侧只是第二道比对。
 *
 * 平铺纹理与缓冲的坐标按 D3D11 规格以块为单位，不是像素或字节（5.9.3.1）。UpdateTiles 与
 * CopyTiles 的源/目的线性缓冲按 64 KiB 一块连续排列，块内是行主序的纹素；32 位格式一个
 * 块是 128×128 纹素，恰好 64 KiB，因此本文件的固定图样可以按块内坐标生成。
 */
#ifndef FL11PROBE_TILE_H
#define FL11PROBE_TILE_H

/* ID3D11Device2、ID3D11DeviceContext2、平铺资源的结构与常量都在 d3d11_2.h。
 * fl11probe.c 只含到 d3d11_1.h；fl11probe_opt.h 已含 d3d11_3.h 时这里也不重复展开。 */
#include <d3d11_2.h>

#define TILE_BYTES 65536u           /* 一个平铺块的字节数（D3D11_2_TILED_RESOURCE_TILE_SIZE_IN_BYTES） */
#define TILE_RES_TILES 4u           /* 平铺缓冲的块数：前 4 块正好覆盖一个 2×2 或一行 4 块的区域 */
#define TILE_POOL_TILES 8u          /* 一个池里放两组 4 块，供 CopyTiles 与 CopyTileMappings 分开使用 */
#define TILE_TEX_W 512u            /* 纹理总尺寸；32 位格式一块 128×128，因此一行 4 块 */
#define TILE_TEX_H 512u
#define TILE_TEX_MIPS 10u          /* 512、256、128 用标准块形状，更小的 mip 可以由实现打包，也可以不打包 */
#define TILE_TEX_TW 128u           /* 32 位、1 个采样时一块的宽高（规格 5.9.2.8.2） */
#define TILE_TEX_TH 128u
#define TILE_TEX_READ_W (3u * TILE_TEX_TW) /* 只读已映射的前 3 块 */
#define TILE_TEX_READ_H TILE_TEX_TH
#define TILE_TEX_READ_PIXELS (TILE_TEX_READ_W * TILE_TEX_READ_H)
#define TILE_TEX_READ_WORDS (TILE_TEX_READ_PIXELS * 4u)
#define TILE_BUF_WORDS (TILE_RES_TILES * (TILE_BYTES / 4u)) /* 4 块 × 16384 个 32 位字 */

/* 一边的平铺接口。tier 在查询失败时为 -1；两路的接口都只在一次子测试内有效。 */
typedef struct {
   ID3D11Device2 *dev2;
   ID3D11DeviceContext2 *ctx2;
   int tier;
   /* 参照侧没运行到负载时的原因：tile_gate 记下失败的阶段与 HRESULT；ref_stage 为 NULL 表示接口可用。 */
   const char *ref_stage;
   HRESULT ref_hr;
} tile_dev_t;

/* 一次读回的结果：data 是读回的字数（32 位），失败时为空。 */
typedef struct {
   HRESULT hr;
   const char *stage;
   uint32_t *data;
   SIZE_T words;
} tile_res_t;

/* ---- 档与接口 -------------------------------------------------------------------------------------- */

/* 只查 D3D11_OPTIONS1 的平铺档。查询失败回 -1，平铺资源不支持回 0。 */
static int
tile_tier(pdev_t *d, HRESULT *hr)
{
   D3D11_FEATURE_DATA_D3D11_OPTIONS1 o1;
   memset(&o1, 0, sizeof(o1));
   *hr = d->dev->lpVtbl->CheckFeatureSupport(d->dev, D3D11_FEATURE_D3D11_OPTIONS1, &o1, (UINT)sizeof(o1));
   if (FAILED(*hr)) {
      return -1;
   }
   return (int)o1.TiledResourcesTier;
}

/* 查平铺档并取两路接口。失败时 stage 写明哪一步；平铺档为 0 时 stage 写字段与取值。 */
static int
tile_open(pdev_t *d, tile_dev_t *t, HRESULT *hr, const char **stage)
{
   memset(t, 0, sizeof(*t));
   t->tier = -1;
   *stage = "D3D11_OPTIONS1 query";
   t->tier = tile_tier(d, hr);
   if (t->tier < 0) {
      return 0;
   }
   if (t->tier < 1) {
      *stage = "TiledResourcesTier=0";
      return 0;
   }
   *stage = "QueryInterface ID3D11Device2";
   *hr = d->dev->lpVtbl->QueryInterface(d->dev, &IID_ID3D11Device2, (void **)&t->dev2);
   if (FAILED(*hr) || !t->dev2) {
      t->dev2 = NULL;
      return 0;
   }
   *stage = "QueryInterface ID3D11DeviceContext2";
   *hr = d->ctx->lpVtbl->QueryInterface(d->ctx, &IID_ID3D11DeviceContext2, (void **)&t->ctx2);
   if (FAILED(*hr) || !t->ctx2) {
      t->ctx2 = NULL;
      return 0;
   }
   return 1;
}

static void
tile_release(tile_dev_t *t)
{
   if (t->ctx2) {
      t->ctx2->lpVtbl->Release(t->ctx2);
      t->ctx2 = NULL;
   }
   if (t->dev2) {
      t->dev2->lpVtbl->Release(t->dev2);
      t->dev2 = NULL;
   }
}

/* 每个子测试的公共开头：被测侧不可用时记 SKIP 并回 0；参照侧不可用只打 NOTE，ref_ok 为 0。
 * 被测侧的失败原因是环境不支持（平铺档为 0 或缺 ID3D11.x 接口），不是负载写错，因此记 SKIP。 */
static int
tile_gate(const char *name, pdev_t *dut, pdev_t *ref, tile_dev_t *td, tile_dev_t *tr, int *ref_ok, char *det,
          size_t detsz)
{
   HRESULT hr = S_OK;
   const char *stage = "?";

   *ref_ok = 0;
   memset(td, 0, sizeof(*td));
   td->tier = -1;
   memset(tr, 0, sizeof(*tr));
   tr->tier = -1;
   if (!tile_open(dut, td, &hr, &stage)) {
      if (td->tier == 0) {
         snprintf(det, detsz, "dut TiledResourcesTier=0");
      } else {
         snprintf(det, detsz, "dut %s failed hr=0x%08lx", stage, (unsigned long)hr);
      }
      test_skip(name, det);
      return 0;
   }
   if (!tile_open(ref, tr, &hr, &stage)) {
      tr->ref_stage = stage;
      tr->ref_hr = hr;
      if (tr->tier == 0) {
         printf("    NOTE: %s ref TiledResourcesTier=0, dut only\n", name);
      } else {
         printf("    NOTE: %s ref %s failed hr=0x%08lx, dut only\n", name, stage, (unsigned long)hr);
      }
      fflush(stdout);
   } else {
      *ref_ok = 1;
   }
   return 1;
}

/* PASS 行的 dut only 段：参照侧没运行到负载时写 tile_gate 记下的阶段与 HRESULT，负载失败时写侧函数
 * 给出的阶段与 HRESULT。阶段名总有值，不会把 NULL 交给 %s。 */
static void
tile_ref_only_reason(const tile_dev_t *tr, const tile_res_t *res, char *det, size_t detsz)
{
   const char *stage = res->stage ? res->stage : "unavailable";

   if (tr->ref_stage) {
      if (tr->tier == 0) {
         snprintf(det, detsz, "dut only; ref TiledResourcesTier=0");
      } else {
         snprintf(det, detsz, "dut only; ref %s failed hr=0x%08lx", tr->ref_stage, (unsigned long)tr->ref_hr);
      }
   } else {
      snprintf(det, detsz, "dut only; ref %s failed hr=0x%08lx", stage, (unsigned long)res->hr);
   }
}

/* ---- 建资源与映射 ---------------------------------------------------------------------------------- */

/* 平铺池：缓冲、Usage DEFAULT、只带 TILE_POOL 杂项标志、大小为 64 KiB 的整数倍。 */
static ID3D11Buffer *
tile_mk_pool(pdev_t *d, UINT64 bytes, HRESULT *err)
{
   D3D11_BUFFER_DESC bd;
   memset(&bd, 0, sizeof(bd));
   bd.ByteWidth = (UINT)bytes;
   bd.Usage = D3D11_USAGE_DEFAULT;
   bd.MiscFlags = D3D11_RESOURCE_MISC_TILE_POOL;
   ID3D11Buffer *buf = NULL;
   *err = d->dev->lpVtbl->CreateBuffer(d->dev, &bd, NULL, &buf);
   if (FAILED(*err)) {
      return NULL;
   }
   return buf;
}

/* 平铺缓冲：大小为 64 KiB 的整数倍；bind 只放 SRV / UAV 等允许的绑定标志。 */
static ID3D11Buffer *
tile_mk_tiled_buf(pdev_t *d, UINT bytes, UINT bind, HRESULT *err)
{
   D3D11_BUFFER_DESC bd;
   memset(&bd, 0, sizeof(bd));
   bd.ByteWidth = bytes;
   bd.Usage = D3D11_USAGE_DEFAULT;
   bd.BindFlags = bind;
   bd.MiscFlags = D3D11_RESOURCE_MISC_TILED;
   ID3D11Buffer *buf = NULL;
   *err = d->dev->lpVtbl->CreateBuffer(d->dev, &bd, NULL, &buf);
   if (FAILED(*err)) {
      return NULL;
   }
   return buf;
}

/* 平铺二维纹理：单采样、Usage DEFAULT、只带 TILED 杂项标志。 */
static ID3D11Texture2D *
tile_mk_tiled_tex(pdev_t *d, UINT w, UINT h, UINT mips, DXGI_FORMAT fmt, UINT bind, HRESULT *err)
{
   D3D11_TEXTURE2D_DESC td;
   memset(&td, 0, sizeof(td));
   td.Width = w;
   td.Height = h;
   td.MipLevels = mips;
   td.ArraySize = 1;
   td.Format = fmt;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = bind;
   td.MiscFlags = D3D11_RESOURCE_MISC_TILED;
   ID3D11Texture2D *tex = NULL;
   *err = d->dev->lpVtbl->CreateTexture2D(d->dev, &td, NULL, &tex);
   if (FAILED(*err)) {
      return NULL;
   }
   return tex;
}

/* 把资源开头连续 ntiles 块映射到池里从 pool_start 开始的连续块。坐标与区域都以块为单位。 */
static HRESULT
tile_map_run(tile_dev_t *t, ID3D11Resource *res, UINT ntiles, ID3D11Buffer *pool, UINT pool_start)
{
   D3D11_TILED_RESOURCE_COORDINATE c;
   D3D11_TILE_REGION_SIZE r;
   UINT start = pool_start;
   memset(&c, 0, sizeof(c));
   memset(&r, 0, sizeof(r));
   r.NumTiles = ntiles;
   return t->ctx2->lpVtbl->UpdateTileMappings(t->ctx2, res, 1, &c, &r, pool, 1, NULL, &start, NULL, 0);
}

/* 纹理前 4 块的一行：前 nsrc 块映到池里从 0 开始的块，其余块映成 NULL。Tier 1 下读 NULL 块
 * 未定义，因此负载不读它们；这里把第 4 块映射成 NULL 是为了验证"区域里可以有没映射的块"。 */
static HRESULT
tile_map_row3(tile_dev_t *t, ID3D11Resource *res, ID3D11Buffer *pool)
{
   D3D11_TILED_RESOURCE_COORDINATE c;
   D3D11_TILE_REGION_SIZE r;
   static const UINT flags[2] = { 0u, D3D11_TILE_RANGE_NULL };
   const UINT starts[2] = { 0u, 0u };
   const UINT counts[2] = { 3u, 1u };
   memset(&c, 0, sizeof(c));
   memset(&r, 0, sizeof(r));
   r.NumTiles = 4u;
   r.bUseBox = TRUE;
   r.Width = 4u;
   r.Height = (UINT16)1u;
   r.Depth = (UINT16)1u;
   return t->ctx2->lpVtbl->UpdateTileMappings(t->ctx2, res, 1, &c, &r, pool, 2, flags, starts, counts, 0);
}

/* 缓冲区 SRV / UAV：定格式 R32_UINT 的线性视图，元素数与资源一致。 */
static ID3D11ShaderResourceView *
tile_mk_srv_u32(pdev_t *d, ID3D11Buffer *buf, UINT num, HRESULT *err)
{
   D3D11_SHADER_RESOURCE_VIEW_DESC sd;
   memset(&sd, 0, sizeof(sd));
   sd.Format = DXGI_FORMAT_R32_UINT;
   sd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
   sd.Buffer.FirstElement = 0;
   sd.Buffer.NumElements = num;
   ID3D11ShaderResourceView *srv = NULL;
   *err = d->dev->lpVtbl->CreateShaderResourceView(d->dev, (ID3D11Resource *)buf, &sd, &srv);
   if (FAILED(*err)) {
      return NULL;
   }
   return srv;
}

static ID3D11UnorderedAccessView *
tile_mk_uav_u32(pdev_t *d, ID3D11Buffer *buf, UINT num, HRESULT *err)
{
   D3D11_UNORDERED_ACCESS_VIEW_DESC ud;
   memset(&ud, 0, sizeof(ud));
   ud.Format = DXGI_FORMAT_R32_UINT;
   ud.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
   ud.Buffer.FirstElement = 0;
   ud.Buffer.NumElements = num;
   ID3D11UnorderedAccessView *uav = NULL;
   *err = d->dev->lpVtbl->CreateUnorderedAccessView(d->dev, (ID3D11Resource *)buf, &ud, &uav);
   if (FAILED(*err)) {
      return NULL;
   }
   return uav;
}

/* 平铺纹理的 SRV：单 mip 的 Texture2D 视图。 */
static ID3D11ShaderResourceView *
tile_mk_srv_tex(pdev_t *d, ID3D11Texture2D *tex, HRESULT *err)
{
   D3D11_SHADER_RESOURCE_VIEW_DESC sd;
   memset(&sd, 0, sizeof(sd));
   sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
   sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
   sd.Texture2D.MipLevels = 1;
   ID3D11ShaderResourceView *srv = NULL;
   *err = d->dev->lpVtbl->CreateShaderResourceView(d->dev, (ID3D11Resource *)tex, &sd, &srv);
   if (FAILED(*err)) {
      return NULL;
   }
   return srv;
}

/* 查一块的标准形状与块数。GetResourceTiling 返回 void，失败只能用块数 0 判：平铺资源一定
 * 至少有一块，回 0 说明运行时不认这份资源。 */
static int
tile_query_shape(tile_dev_t *t, ID3D11Resource *res, UINT *ntiles, D3D11_TILE_SHAPE *shape)
{
   D3D11_PACKED_MIP_DESC packed;
   memset(&packed, 0, sizeof(packed));
   memset(shape, 0, sizeof(*shape));
   *ntiles = 0;
   t->dev2->lpVtbl->GetResourceTiling(t->dev2, res, ntiles, &packed, shape, NULL, 0, NULL);
   return *ntiles != 0;
}

/* ---- 固定图样 -------------------------------------------------------------------------------------- */

/* 缓冲的字图样：每 16384 个字换一次块号，因此跨块、跨池位置都能看出映射错位。 */
static uint32_t
tile_word(unsigned i)
{
   return ((i >> 14) * 0x01010101u) + i * 0x9E3779B9u + 0x5A5A5A5Au;
}

static void
tile_fill_words(uint32_t *p, unsigned words)
{
   for (unsigned i = 0; i < words; i++) {
      p[i] = tile_word(i);
   }
}

/* 纹理纹素的图样：块号与块内坐标混进三个颜色通道，alpha 恒为 255。块内布局与块映射到资源的
 * 哪个位置无关（规格 5.9.2.8），所以同一块的内容在 A、B 两处映射下应当读出同样的值。 */
static void
tile_tex_pixel(uint8_t out[4], unsigned tile, unsigned x, unsigned y)
{
   out[0] = (uint8_t)((tile * 61u + x * 13u + y * 7u + 5u) & 0xFFu);
   out[1] = (uint8_t)((tile * 29u + x * 3u + y * 11u + 0xA5u) & 0xFFu);
   out[2] = (uint8_t)((tile * 17u + x * 5u + y * 37u) & 0xFFu);
   out[3] = 0xFFu;
}

/* 一块 128×128、32 位的纹理放进 64 KiB：按行主序填满，便于 UpdateTiles 按块接收。 */
static void
tile_fill_tex(uint8_t *p, unsigned ntiles)
{
   for (unsigned t = 0; t < ntiles; t++) {
      uint8_t *tile = p + (SIZE_T)t * TILE_BYTES;
      for (unsigned y = 0; y < TILE_TEX_TH; y++) {
         for (unsigned x = 0; x < TILE_TEX_TW; x++) {
            tile_tex_pixel(tile + ((SIZE_T)y * TILE_TEX_TW + x) * 4u, t, x, y);
         }
      }
   }
}

/* 已映射的 3 块区域读出后的期望值：每个纹素的 RGBA 各占一个 32 位字（低 8 位）。 */
static void
tile_tex_expected(uint32_t *out)
{
   for (unsigned y = 0; y < TILE_TEX_READ_H; y++) {
      for (unsigned x = 0; x < TILE_TEX_READ_W; x++) {
         uint8_t px[4];
         const unsigned t = x / TILE_TEX_TW;
         tile_tex_pixel(px, t, x % TILE_TEX_TW, y);
         const size_t o = ((size_t)y * TILE_TEX_READ_W + x) * 4u;
         for (unsigned c = 0; c < 4u; c++) {
            out[o + c] = px[c];
         }
      }
   }
}

/* ---- 计算着色器的负载 ------------------------------------------------------------------------------ */

/* 平铺缓冲写：块号与字序号按 tile_word 的同一算式，CPU 期望值用 tile_word 生成。 */
#define TILE_HLSL_BUF_WRITE                                   \
   "RWBuffer<uint> g_uav : register(u0);\n"                   \
   "[numthreads(64,1,1)]\n"                                    \
   "void tile_buf_write(uint3 id : SV_DispatchThreadID) {\n"   \
   "  uint i = id.x;\n"                                        \
   "  g_uav[i] = ((i >> 14u) * 0x01010101u) + i * 0x9E3779B9u + 0x5A5A5A5Au;\n" \
   "}\n"

/* 平铺缓冲读：经 SRV 原样搬进结构化缓冲；比对只做逐字节相等。 */
#define TILE_HLSL_BUF_READ                                    \
   "Buffer<uint> g_srv : register(t0);\n"                     \
   "RWStructuredBuffer<uint> g_out : register(u0);\n"         \
   "[numthreads(64,1,1)]\n"                                    \
   "void tile_buf_read(uint3 id : SV_DispatchThreadID) {\n"    \
   "  g_out[id.x] = g_srv[id.x];\n"                            \
   "}\n"

/* 平铺纹理读：只按已映射的 3 块（384×128）取纹素；Load 不经过采样器，读回的值按 UNORM 换回
 * 8 位码。输出是 384×128 个 uint4，便于与 CPU 期望值逐字比。 */
#define TILE_HLSL_TEX_READ                                                                                          \
   "Texture2D<float4> g_tex : register(t0);\n"                                                                      \
   "RWStructuredBuffer<uint4> g_out : register(u0);\n"                                                              \
   "[numthreads(16,16,1)]\n"                                                                                        \
   "void tile_map_tex2d(uint3 id : SV_DispatchThreadID) {\n"                                                        \
   "  float4 c = g_tex.Load(int3((int)id.x, (int)id.y, 0));\n"                                                      \
   "  g_out[id.y * 384u + id.x] = uint4((uint)(c.x * 255.0 + 0.5), (uint)(c.y * 255.0 + 0.5),\n"                    \
   "                                    (uint)(c.z * 255.0 + 0.5), (uint)(c.w * 255.0 + 0.5));\n"                   \
   "}\n"

/* 派发一次写 UAV 的负载。 */
static int
tile_run_buf_write(pdev_t *d, ID3DBlob *blob, ID3D11UnorderedAccessView *uav, UINT words, HRESULT *hr,
                   const char **stage)
{
   ID3D11ComputeShader *cs = NULL;
   *stage = "CreateComputeShader";
   cs = mk_cs(d, blob, hr);
   if (!cs) {
      return 0;
   }
   *stage = "Dispatch";
   d->ctx->lpVtbl->CSSetUnorderedAccessViews(d->ctx, 0, 1, &uav, NULL);
   d->ctx->lpVtbl->CSSetShader(d->ctx, cs, NULL, 0);
   d->ctx->lpVtbl->Dispatch(d->ctx, words / 64u, 1, 1);
   cs_unbind_all(d);
   cs->lpVtbl->Release(cs);
   return 1;
}

/* 派发一次"经 SRV 读、写结构化输出"的负载，读回输出缓冲。返回的 data 由调用方 free。
 * 输出元素是 32 位字，因此调用方给的字数就是元素数。 */
static int
tile_run_buf_read(pdev_t *d, ID3DBlob *blob, ID3D11ShaderResourceView *srv, UINT words, uint32_t **out, HRESULT *hr,
                  const char **stage)
{
   ID3D11Buffer *ob = NULL;
   ID3D11UnorderedAccessView *uav = NULL;
   ID3D11ComputeShader *cs = NULL;
   rb_t rb;
   memset(&rb, 0, sizeof(rb));
   *out = NULL;

   *stage = "CreateBuffer(output)";
   ob = mk_buffer(d, words * 4u, D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4, NULL, hr);
   if (!ob) {
      goto fail;
   }
   *stage = "CreateUnorderedAccessView(output)";
   uav = mk_uav_struct(d, ob, words, hr);
   if (!uav) {
      goto fail;
   }
   *stage = "CreateComputeShader";
   cs = mk_cs(d, blob, hr);
   if (!cs) {
      goto fail;
   }
   *stage = "Dispatch";
   d->ctx->lpVtbl->CSSetShaderResources(d->ctx, 0, 1, &srv);
   d->ctx->lpVtbl->CSSetUnorderedAccessViews(d->ctx, 0, 1, &uav, NULL);
   d->ctx->lpVtbl->CSSetShader(d->ctx, cs, NULL, 0);
   d->ctx->lpVtbl->Dispatch(d->ctx, words / 64u, 1, 1);
   cs_unbind_all(d);
   *stage = "readback";
   if (!readback_buffer(d->dev, d->ctx, ob, &rb, hr)) {
      goto fail;
   }
   *out = (uint32_t *)rb.data;
   if (cs) {
      cs->lpVtbl->Release(cs);
   }
   uav->lpVtbl->Release(uav);
   ob->lpVtbl->Release(ob);
   return 1;

fail:
   if (cs) {
      cs->lpVtbl->Release(cs);
   }
   if (uav) {
      uav->lpVtbl->Release(uav);
   }
   if (ob) {
      ob->lpVtbl->Release(ob);
   }
   free(rb.data);
   return 0;
}

/* 派发一次纹理读负载，读回 384×128 个 uint4（每像素 4 个字）。data 由调用方 free。 */
static int
tile_run_tex_read(pdev_t *d, ID3DBlob *blob, ID3D11ShaderResourceView *srv, uint32_t **out, HRESULT *hr,
                  const char **stage)
{
   ID3D11Buffer *ob = NULL;
   ID3D11UnorderedAccessView *uav = NULL;
   ID3D11ComputeShader *cs = NULL;
   rb_t rb;
   memset(&rb, 0, sizeof(rb));
   *out = NULL;

   *stage = "CreateBuffer(output)";
   ob = mk_buffer(d, TILE_TEX_READ_PIXELS * 16u, D3D11_BIND_UNORDERED_ACCESS,
                  D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 16, NULL, hr);
   if (!ob) {
      goto fail;
   }
   *stage = "CreateUnorderedAccessView(output)";
   uav = mk_uav_struct(d, ob, TILE_TEX_READ_PIXELS, hr);
   if (!uav) {
      goto fail;
   }
   *stage = "CreateComputeShader";
   cs = mk_cs(d, blob, hr);
   if (!cs) {
      goto fail;
   }
   *stage = "Dispatch";
   d->ctx->lpVtbl->CSSetShaderResources(d->ctx, 0, 1, &srv);
   d->ctx->lpVtbl->CSSetUnorderedAccessViews(d->ctx, 0, 1, &uav, NULL);
   d->ctx->lpVtbl->CSSetShader(d->ctx, cs, NULL, 0);
   d->ctx->lpVtbl->Dispatch(d->ctx, TILE_TEX_READ_W / 16u, TILE_TEX_READ_H / 16u, 1);
   cs_unbind_all(d);
   *stage = "readback";
   if (!readback_buffer(d->dev, d->ctx, ob, &rb, hr)) {
      goto fail;
   }
   *out = (uint32_t *)rb.data;
   if (cs) {
      cs->lpVtbl->Release(cs);
   }
   uav->lpVtbl->Release(uav);
   ob->lpVtbl->Release(ob);
   return 1;

fail:
   if (cs) {
      cs->lpVtbl->Release(cs);
   }
   if (uav) {
      uav->lpVtbl->Release(uav);
   }
   if (ob) {
      ob->lpVtbl->Release(ob);
   }
   free(rb.data);
   return 0;
}

/* ---- tile_caps ------------------------------------------------------------------------------------- */

typedef struct {
   int ok;
   UINT tex_tiles, buf_tiles;
   D3D11_TILE_SHAPE tex_shape, buf_shape;
   D3D11_PACKED_MIP_DESC packed;
} tile_caps_res;

/* 两边各打印一遍。平铺档 0 时侧函数不会被调用（调用方按 tile_gate 的结论记 SKIP/NOTE）。
 * 打包 mip 的个数与打包块起点是实现自定的，纹理总块数也随之不同，这三项只打印。
 * 判据用两边的标准块形状；缓冲的块数由大小除以 64 KiB 确定，可以比较。 */
static void
tile_caps_side(const char *side, pdev_t *d, tile_dev_t *t, tile_caps_res *r)
{
   D3D11_FEATURE_DATA_D3D11_OPTIONS2 o2;
   ID3D11Texture2D *tex = NULL;
   ID3D11Buffer *buf = NULL;
   HRESULT hr = S_OK;

   memset(r, 0, sizeof(*r));
   memset(&o2, 0, sizeof(o2));
   hr = d->dev->lpVtbl->CheckFeatureSupport(d->dev, D3D11_FEATURE_D3D11_OPTIONS2, &o2, (UINT)sizeof(o2));
   if (FAILED(hr)) {
      printf("    tile_caps %s D3D11_OPTIONS2 query failed hr=0x%08lx\n", side, (unsigned long)hr);
   } else {
      printf("    tile_caps %s TiledResourcesTier=%d D3D11_OPTIONS2.TiledResourcesTier=%d\n", side, t->tier,
             (int)o2.TiledResourcesTier);
   }

   tex = tile_mk_tiled_tex(d, TILE_TEX_W, TILE_TEX_H, TILE_TEX_MIPS, DXGI_FORMAT_R8G8B8A8_UNORM, 0, &hr);
   if (!tex) {
      printf("    tile_caps %s CreateTexture2D(tiled 512x512 10 mips) failed hr=0x%08lx\n", side, (unsigned long)hr);
   } else {
      if (!tile_query_shape(t, (ID3D11Resource *)tex, &r->tex_tiles, &r->tex_shape)) {
         printf("    tile_caps %s GetResourceTiling(texture) returned 0 tiles\n", side);
      } else {
         D3D11_PACKED_MIP_DESC packed;
         memset(&packed, 0, sizeof(packed));
         /* 再查一次打包信息：tile_query_shape 为了共用只取了块数与形状。 */
         t->dev2->lpVtbl->GetResourceTiling(t->dev2, (ID3D11Resource *)tex, NULL, &packed, NULL, NULL, 0, NULL);
         r->packed = packed;
         printf("    tile_caps %s texture tiles=%u shape=%ux%ux%u packed_mips=%u packed_tiles=%u"
                " packed_start=%u standard_mips=%u\n",
                side, r->tex_tiles, r->tex_shape.WidthInTexels, r->tex_shape.HeightInTexels,
                r->tex_shape.DepthInTexels, (unsigned)packed.NumPackedMips, packed.NumTilesForPackedMips,
                packed.StartTileIndexInOverallResource, (unsigned)packed.NumStandardMips);
         r->ok = 1;
      }
   }

   buf = tile_mk_tiled_buf(d, 2u * TILE_BYTES, 0, &hr);
   if (!buf) {
      printf("    tile_caps %s CreateBuffer(tiled 131072 bytes) failed hr=0x%08lx\n", side, (unsigned long)hr);
      r->ok = 0;
   } else {
      if (!tile_query_shape(t, (ID3D11Resource *)buf, &r->buf_tiles, &r->buf_shape)) {
         printf("    tile_caps %s GetResourceTiling(buffer) returned 0 tiles\n", side);
         r->ok = 0;
      } else {
         printf("    tile_caps %s buffer bytes=131072 tiles=%u shape=%ux%ux%u\n", side, r->buf_tiles,
                r->buf_shape.WidthInTexels, r->buf_shape.HeightInTexels, r->buf_shape.DepthInTexels);
      }
   }

   /* 各格式的 TILED 位：应用侧看的是 FORMAT_SUPPORT2 的 TILED 位（0x200）。含模板的格式按
    * 规格 5.9.2.5.1 不支持平铺资源；运行时不接受对深度模板格式查 FORMAT_SUPPORT2（回
    * E_FAIL），所以这里只列普通颜色与缓冲格式。 */
   {
      static const struct {
         const char *name;
         DXGI_FORMAT fmt;
      } fmts[] = {
         { "R8_UNORM", DXGI_FORMAT_R8_UNORM },
         { "R8G8B8A8_UNORM", DXGI_FORMAT_R8G8B8A8_UNORM },
         { "R16G16B16A16_FLOAT", DXGI_FORMAT_R16G16B16A16_FLOAT },
         { "R32G32B32A32_FLOAT", DXGI_FORMAT_R32G32B32A32_FLOAT },
         { "BC1_UNORM", DXGI_FORMAT_BC1_UNORM },
         { "BC7_UNORM", DXGI_FORMAT_BC7_UNORM },
         { "R32_UINT", DXGI_FORMAT_R32_UINT },
      };
      for (size_t i = 0; i < sizeof(fmts) / sizeof(fmts[0]); i++) {
         D3D11_FEATURE_DATA_FORMAT_SUPPORT2 fs;
         memset(&fs, 0, sizeof(fs));
         fs.InFormat = fmts[i].fmt;
         hr = d->dev->lpVtbl->CheckFeatureSupport(d->dev, D3D11_FEATURE_FORMAT_SUPPORT2, &fs, (UINT)sizeof(fs));
         if (FAILED(hr)) {
            printf("    tile_caps %s %-22s FORMAT_SUPPORT2 query failed hr=0x%08lx\n", side, fmts[i].name,
                   (unsigned long)hr);
         } else {
            printf("    tile_caps %s %-22s support2=0x%08x tiled=%d\n", side, fmts[i].name,
                   (unsigned)fs.OutFormatSupport2,
                   (fs.OutFormatSupport2 & D3D11_FORMAT_SUPPORT2_TILED) != 0);
         }
      }
   }

   if (buf) {
      buf->lpVtbl->Release(buf);
   }
   if (tex) {
      tex->lpVtbl->Release(tex);
   }
}

static void
t_tile_caps(pdev_t *dut, pdev_t *ref)
{
   tile_dev_t td, tr;
   tile_caps_res dc, rc;
   char det[320] = "";
   int ok = 1, ref_ok = 0;
   char dtex[64], rtex[64], dbuf[64], rbuf[64];

   if (!tile_gate("tile_caps", dut, ref, &td, &tr, &ref_ok, det, sizeof(det))) {
      goto done;
   }
   g_step = "tile_caps dut";
   tile_caps_side("dut", dut, &td, &dc);
   if (!dc.ok) {
      test_fail("tile_caps", "dut GetResourceTiling or resource creation failed, see lines above");
      goto done;
   }
   if (ref_ok) {
      g_step = "tile_caps ref";
      tile_caps_side("ref", ref, &tr, &rc);
      if (!rc.ok) {
         printf("    NOTE: tile_caps ref tiling query failed; dut shapes are reported only\n");
         fflush(stdout);
         ref_ok = 0;
      }
   }

   snprintf(dtex, sizeof(dtex), "%ux%ux%u", dc.tex_shape.WidthInTexels, dc.tex_shape.HeightInTexels,
            dc.tex_shape.DepthInTexels);
   snprintf(dbuf, sizeof(dbuf), "%ux%ux%u", dc.buf_shape.WidthInTexels, dc.buf_shape.HeightInTexels,
            dc.buf_shape.DepthInTexels);
   if (ref_ok) {
      snprintf(rtex, sizeof(rtex), "%ux%ux%u", rc.tex_shape.WidthInTexels, rc.tex_shape.HeightInTexels,
               rc.tex_shape.DepthInTexels);
      snprintf(rbuf, sizeof(rbuf), "%ux%ux%u", rc.buf_shape.WidthInTexels, rc.buf_shape.HeightInTexels,
               rc.buf_shape.DepthInTexels);
      if (strcmp(dtex, rtex) != 0) {
         snprintf(det + strlen(det), sizeof(det) - strlen(det), "texture shape got=%s want=%s", dtex, rtex);
         ok = 0;
      }
      if (strcmp(dbuf, rbuf) != 0) {
         if (det[0] && strlen(det) < sizeof(det)) {
            snprintf(det + strlen(det), sizeof(det) - strlen(det), "; ");
         }
         snprintf(det + strlen(det), sizeof(det) - strlen(det), "buffer shape got=%s want=%s", dbuf, rbuf);
         ok = 0;
      }
      if (dc.buf_tiles != rc.buf_tiles) {
         if (det[0] && strlen(det) < sizeof(det)) {
            snprintf(det + strlen(det), sizeof(det) - strlen(det), "; ");
         }
         snprintf(det + strlen(det), sizeof(det) - strlen(det), "buffer tiles got=%u want=%u", dc.buf_tiles,
                  rc.buf_tiles);
         ok = 0;
      }
   }

   if (ok) {
      snprintf(det, sizeof(det), "texture %s, %u tiles, buffer %s, %u tiles%s", dtex, dc.tex_tiles, dbuf,
               dc.buf_tiles, ref_ok ? "" : ", dut only");
      test_pass("tile_caps", det);
   } else {
      test_fail("tile_caps", det);
   }
done:
   tile_release(&tr);
   tile_release(&td);
}

/* ---- tile_map_tex2d -------------------------------------------------------------------------------- */

/* 一边：建 512×512 的平铺纹理、池、映射前 3 块、UpdateTiles 写图样，再由计算着色器读前 3 块。
 * 第 4 块映成 NULL，负载不读它：Tier 1 下读 NULL 块未定义。 */
static int
tile_map_tex2d_side(pdev_t *d, tile_dev_t *t, ID3DBlob *blob, uint32_t *out_words, HRESULT *hr, const char **stage)
{
   ID3D11Texture2D *tex = NULL;
   ID3D11Buffer *pool = NULL;
   ID3D11ShaderResourceView *srv = NULL;
   uint8_t *src = NULL;
   D3D11_TILE_REGION_SIZE region;
   D3D11_TILED_RESOURCE_COORDINATE coord;
   uint32_t *read = NULL;
   int ok = 0;

   *stage = "CreateTexture2D";
   tex = tile_mk_tiled_tex(d, TILE_TEX_W, TILE_TEX_H, 1, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_SHADER_RESOURCE, hr);
   if (!tex) {
      goto done;
   }
   *stage = "GetResourceTiling";
   {
      UINT ntiles = 0;
      D3D11_TILE_SHAPE shape;
      if (!tile_query_shape(t, (ID3D11Resource *)tex, &ntiles, &shape)) {
         *hr = E_FAIL;
         goto done;
      }
      if (shape.WidthInTexels != TILE_TEX_TW || shape.HeightInTexels != TILE_TEX_TH ||
          shape.DepthInTexels != 1u) {
         printf("    tile_map_tex2d block shape=%ux%ux%u, want %ux%ux1\n", shape.WidthInTexels,
                shape.HeightInTexels, shape.DepthInTexels, TILE_TEX_TW, TILE_TEX_TH);
         fflush(stdout);
         *hr = E_INVALIDARG;
         goto done;
      }
      if (ntiles < 4u) {
         printf("    tile_map_tex2d resource has %u tiles, want at least 4\n", ntiles);
         fflush(stdout);
         *hr = E_INVALIDARG;
         goto done;
      }
   }

   *stage = "CreateBuffer(tile pool)";
   pool = tile_mk_pool(d, 4u * (UINT64)TILE_BYTES, hr);
   if (!pool) {
      goto done;
   }
   *stage = "UpdateTileMappings(3 mapped, 1 NULL)";
   *hr = tile_map_row3(t, (ID3D11Resource *)tex, pool);
   if (FAILED(*hr)) {
      goto done;
   }

   *stage = "UpdateTiles";
   src = malloc(3u * TILE_BYTES);
   if (!src) {
      *hr = E_OUTOFMEMORY;
      goto done;
   }
   tile_fill_tex(src, 3u);
   memset(&coord, 0, sizeof(coord));
   memset(&region, 0, sizeof(region));
   region.NumTiles = 3u;
   region.bUseBox = TRUE;
   region.Width = 3u;
   region.Height = (UINT16)1u;
   region.Depth = (UINT16)1u;
   t->ctx2->lpVtbl->UpdateTiles(t->ctx2, (ID3D11Resource *)tex, &coord, &region, src, 0);

   *stage = "CreateShaderResourceView";
   srv = tile_mk_srv_tex(d, tex, hr);
   if (!srv) {
      goto done;
   }
   *stage = "read mapped range";
   if (!tile_run_tex_read(d, blob, srv, &read, hr, stage)) {
      goto done;
   }
   memcpy(out_words, read, TILE_TEX_READ_WORDS * sizeof(uint32_t));
   ok = 1;

done:
   if (srv) {
      srv->lpVtbl->Release(srv);
   }
   if (pool) {
      pool->lpVtbl->Release(pool);
   }
   if (tex) {
      tex->lpVtbl->Release(tex);
   }
   free(read);
   free(src);
   return ok;
}

static void
t_tile_map_tex2d(pdev_t *dut, pdev_t *ref)
{
   tile_dev_t td, tr;
   ID3DBlob *blob = NULL;
   uint32_t *dw = NULL, *rw = NULL, *exp = NULL;
   tile_res_t a, b;
   cmp_t r;
   char det[320] = "";
   int ok = 1, ref_ok = 0, ds = 0, rs = 0;

   memset(&a, 0, sizeof(a));
   memset(&b, 0, sizeof(b));
   if (!tile_gate("tile_map_tex2d", dut, ref, &td, &tr, &ref_ok, det, sizeof(det))) {
      goto done;
   }
   g_step = "tile_map_tex2d compile";
   blob = compile_hlsl(TILE_HLSL_TEX_READ, "tile_map_tex2d", "cs_5_0");
   if (!blob) {
      test_skip("tile_map_tex2d", "no D3DCompile / shader compile failed, see line above");
      goto done;
   }
   dw = malloc(TILE_TEX_READ_WORDS * sizeof(uint32_t));
   rw = malloc(TILE_TEX_READ_WORDS * sizeof(uint32_t));
   exp = malloc(TILE_TEX_READ_WORDS * sizeof(uint32_t));
   if (!dw || !rw || !exp) {
      test_fail("tile_map_tex2d", "malloc failed");
      goto done;
   }

   g_step = "tile_map_tex2d dut";
   ds = tile_map_tex2d_side(dut, &td, blob, dw, &a.hr, &a.stage);
   if (ref_ok) {
      g_step = "tile_map_tex2d ref";
      rs = tile_map_tex2d_side(ref, &tr, blob, rw, &b.hr, &b.stage);
      if (!rs) {
         printf("    NOTE: tile_map_tex2d ref not run: %s failed hr=0x%08lx\n", b.stage, (unsigned long)b.hr);
         fflush(stdout);
      }
   }
   if (!ds) {
      snprintf(det, sizeof(det), "dut %s failed hr=0x%08lx", a.stage, (unsigned long)a.hr);
      test_fail("tile_map_tex2d", det);
      goto done;
   }

   tile_tex_expected(exp);
   cmp_bytes(dw, exp, TILE_TEX_READ_WORDS * sizeof(uint32_t), &r);
   if (!r.ok) {
      snprintf(det, sizeof(det), "dut vs expected word %zu: got 0x%08x want 0x%08x", r.pos / 4u, r.got, r.want);
      ok = 0;
   }
   if (ok && rs) {
      cmp_bytes(dw, rw, TILE_TEX_READ_WORDS * sizeof(uint32_t), &r);
      if (!r.ok) {
         snprintf(det, sizeof(det), "dut vs ref word %zu: got 0x%08x want 0x%08x", r.pos / 4u, r.got, r.want);
         ok = 0;
      }
   }
   if (ok) {
      if (rs) {
         test_pass("tile_map_tex2d", "3 of 4 tiles mapped, UpdateTiles then SRV read of the mapped range, 384x128 match");
      } else {
         snprintf(det, sizeof(det), "dut only; ref %s failed hr=0x%08lx", b.stage, (unsigned long)b.hr);
         test_pass("tile_map_tex2d", det);
      }
   } else {
      test_fail("tile_map_tex2d", det);
   }
done:
   free(dw);
   free(rw);
   free(exp);
   if (blob) {
      blob->lpVtbl->Release(blob);
   }
   tile_release(&tr);
   tile_release(&td);
}

/* ---- tile_map_buf ---------------------------------------------------------------------------------- */

/* 一边：平铺缓冲 4 块全部映射到池的 4 块；计算着色器先经 UAV 写、再经 SRV 读进输出缓冲。 */
static int
tile_map_buf_side(pdev_t *d, tile_dev_t *t, ID3DBlob *write, ID3DBlob *rd, tile_res_t *res)
{
   ID3D11Buffer *buf = NULL, *pool = NULL;
   ID3D11ShaderResourceView *srv = NULL;
   ID3D11UnorderedAccessView *uav = NULL;
   HRESULT hr = S_OK;
   const char *stage = "CreateBuffer(tiled)";
   int ok = 0;

   memset(res, 0, sizeof(*res));
   res->stage = stage;
   buf = tile_mk_tiled_buf(d, TILE_RES_TILES * TILE_BYTES, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS,
                           &hr);
   if (!buf) {
      goto done;
   }
   res->stage = "CreateBuffer(tile pool)";
   pool = tile_mk_pool(d, TILE_RES_TILES * (UINT64)TILE_BYTES, &hr);
   if (!pool) {
      goto done;
   }
   res->stage = "UpdateTileMappings";
   hr = tile_map_run(t, (ID3D11Resource *)buf, TILE_RES_TILES, pool, 0u);
   if (FAILED(hr)) {
      goto done;
   }
   res->stage = "CreateShaderResourceView";
   srv = tile_mk_srv_u32(d, buf, TILE_BUF_WORDS, &hr);
   if (!srv) {
      goto done;
   }
   res->stage = "CreateUnorderedAccessView";
   uav = tile_mk_uav_u32(d, buf, TILE_BUF_WORDS, &hr);
   if (!uav) {
      goto done;
   }
   res->stage = "UAV write dispatch";
   if (!tile_run_buf_write(d, write, uav, TILE_BUF_WORDS, &hr, &stage)) {
      res->stage = stage;
      goto done;
   }
   res->stage = "SRV read dispatch";
   if (!tile_run_buf_read(d, rd, srv, TILE_BUF_WORDS, &res->data, &hr, &stage)) {
      res->stage = stage;
      goto done;
   }
   res->words = TILE_BUF_WORDS;
   ok = 1;

done:
   if (!ok) {
      res->hr = hr;
      free(res->data);
      res->data = NULL;
   }
   if (uav) {
      uav->lpVtbl->Release(uav);
   }
   if (srv) {
      srv->lpVtbl->Release(srv);
   }
   if (pool) {
      pool->lpVtbl->Release(pool);
   }
   if (buf) {
      buf->lpVtbl->Release(buf);
   }
   return ok;
}

static void
t_tile_map_buf(pdev_t *dut, pdev_t *ref)
{
   tile_dev_t td, tr;
   ID3DBlob *wb = NULL, *rb = NULL;
   tile_res_t a, b;
   uint32_t *exp = NULL;
   cmp_t r;
   char det[320] = "";
   int ok = 1, ref_ok = 0, ds = 0, rs = 0;

   memset(&a, 0, sizeof(a));
   memset(&b, 0, sizeof(b));
   if (!tile_gate("tile_map_buf", dut, ref, &td, &tr, &ref_ok, det, sizeof(det))) {
      goto done;
   }
   g_step = "tile_map_buf compile";
   wb = compile_hlsl(TILE_HLSL_BUF_WRITE, "tile_buf_write", "cs_5_0");
   rb = compile_hlsl(TILE_HLSL_BUF_READ, "tile_buf_read", "cs_5_0");
   if (!wb || !rb) {
      test_skip("tile_map_buf", "no D3DCompile / shader compile failed, see line above");
      goto done;
   }
   exp = malloc(TILE_BUF_WORDS * sizeof(uint32_t));
   if (!exp) {
      test_fail("tile_map_buf", "malloc failed");
      goto done;
   }
   g_step = "tile_map_buf dut";
   ds = tile_map_buf_side(dut, &td, wb, rb, &a);
   if (ref_ok) {
      g_step = "tile_map_buf ref";
      rs = tile_map_buf_side(ref, &tr, wb, rb, &b);
      if (!rs) {
         printf("    NOTE: tile_map_buf ref not run: %s failed hr=0x%08lx\n", b.stage, (unsigned long)b.hr);
         fflush(stdout);
      }
   }
   if (!ds) {
      snprintf(det, sizeof(det), "dut %s failed hr=0x%08lx", a.stage, (unsigned long)a.hr);
      test_fail("tile_map_buf", det);
      goto done;
   }

   tile_fill_words(exp, TILE_BUF_WORDS);
   cmp_bytes(a.data, exp, TILE_BUF_WORDS * sizeof(uint32_t), &r);
   if (!r.ok) {
      snprintf(det, sizeof(det), "dut vs expected word %zu: got 0x%08x want 0x%08x", r.pos / 4u, r.got, r.want);
      ok = 0;
   }
   if (ok && rs) {
      cmp_bytes(a.data, b.data, TILE_BUF_WORDS * sizeof(uint32_t), &r);
      if (!r.ok) {
         snprintf(det, sizeof(det), "dut vs ref word %zu: got 0x%08x want 0x%08x", r.pos / 4u, r.got, r.want);
         ok = 0;
      }
   }
   if (ok) {
      if (rs) {
         test_pass("tile_map_buf", "4 mapped tiles, UAV write then SRV read, 262144 bytes identical");
      } else {
         snprintf(det, sizeof(det), "dut only; ref %s failed hr=0x%08lx", b.stage, (unsigned long)b.hr);
         test_pass("tile_map_buf", det);
      }
   } else {
      test_fail("tile_map_buf", det);
   }
done:
   free(a.data);
   free(b.data);
   free(exp);
   if (rb) {
      rb->lpVtbl->Release(rb);
   }
   if (wb) {
      wb->lpVtbl->Release(wb);
   }
   tile_release(&tr);
   tile_release(&td);
}

/* ---- tile_copy_tiles ------------------------------------------------------------------------------- */

/* 一边：A、B 两份平铺缓冲分别映射到池的前后两组块；A 用 UpdateTiles 写图样，A→线性缓冲→B 双向
 * CopyTiles，最后读回线性缓冲，再经 SRV 读回 B。两个方向都要等于同一份图样。 */
static int
tile_copy_tiles_side(pdev_t *d, tile_dev_t *t, ID3DBlob *rd, tile_res_t *linear_res, tile_res_t *b_res)
{
   ID3D11Buffer *a = NULL, *b = NULL, *pool = NULL, *linear = NULL;
   ID3D11ShaderResourceView *srv = NULL;
   uint32_t *src = NULL;
   D3D11_TILED_RESOURCE_COORDINATE coord;
   D3D11_TILE_REGION_SIZE region;
   rb_t rb;
   HRESULT hr = S_OK;
   const char *stage = "CreateBuffer(tiled A)";
   int ok = 0;

   memset(linear_res, 0, sizeof(*linear_res));
   memset(b_res, 0, sizeof(*b_res));
   memset(&rb, 0, sizeof(rb));
   linear_res->stage = stage;
   b_res->stage = stage;

   a = tile_mk_tiled_buf(d, TILE_RES_TILES * TILE_BYTES, 0, &hr);
   if (!a) {
      goto done;
   }
   linear_res->stage = "CreateBuffer(tiled B)";
   b_res->stage = linear_res->stage;
   b = tile_mk_tiled_buf(d, TILE_RES_TILES * TILE_BYTES, D3D11_BIND_SHADER_RESOURCE, &hr);
   if (!b) {
      goto done;
   }
   linear_res->stage = "CreateBuffer(tile pool)";
   b_res->stage = linear_res->stage;
   pool = tile_mk_pool(d, TILE_POOL_TILES * (UINT64)TILE_BYTES, &hr);
   if (!pool) {
      goto done;
   }
   linear_res->stage = "UpdateTileMappings(A)";
   b_res->stage = linear_res->stage;
   hr = tile_map_run(t, (ID3D11Resource *)a, TILE_RES_TILES, pool, 0u);
   if (FAILED(hr)) {
      goto done;
   }
   linear_res->stage = "UpdateTileMappings(B)";
   b_res->stage = linear_res->stage;
   hr = tile_map_run(t, (ID3D11Resource *)b, TILE_RES_TILES, pool, TILE_RES_TILES);
   if (FAILED(hr)) {
      goto done;
   }

   linear_res->stage = "UpdateTiles(A)";
   b_res->stage = linear_res->stage;
   src = malloc(TILE_RES_TILES * TILE_BYTES);
   if (!src) {
      hr = E_OUTOFMEMORY;
      goto done;
   }
   tile_fill_words(src, TILE_BUF_WORDS);
   memset(&coord, 0, sizeof(coord));
   memset(&region, 0, sizeof(region));
   region.NumTiles = TILE_RES_TILES;
   t->ctx2->lpVtbl->UpdateTiles(t->ctx2, (ID3D11Resource *)a, &coord, &region, src, 0);

   linear_res->stage = "CreateBuffer(linear)";
   b_res->stage = linear_res->stage;
   linear = mk_buffer(d, TILE_RES_TILES * TILE_BYTES, 0, 0, 0, NULL, &hr);
   if (!linear) {
      goto done;
   }
   /* 平铺缓冲与线性缓冲的互拷：方向由标志决定，两遍都要走同一个线性缓冲。 */
   linear_res->stage = "CopyTiles(tiled A -> linear)";
   b_res->stage = linear_res->stage;
   t->ctx2->lpVtbl->CopyTiles(t->ctx2, (ID3D11Resource *)a, &coord, &region, linear, 0u,
                              D3D11_TILE_COPY_SWIZZLED_TILED_RESOURCE_TO_LINEAR_BUFFER);
   linear_res->stage = "CopyTiles(linear -> tiled B)";
   b_res->stage = linear_res->stage;
   t->ctx2->lpVtbl->CopyTiles(t->ctx2, (ID3D11Resource *)b, &coord, &region, linear, 0u,
                              D3D11_TILE_COPY_LINEAR_BUFFER_TO_SWIZZLED_TILED_RESOURCE);

   linear_res->stage = "readback linear";
   b_res->stage = linear_res->stage;
   if (!readback_buffer(d->dev, d->ctx, linear, &rb, &hr)) {
      goto done;
   }
   linear_res->data = (uint32_t *)rb.data;
   linear_res->words = TILE_BUF_WORDS;
   rb.data = NULL;

   b_res->stage = "CreateShaderResourceView(B)";
   srv = tile_mk_srv_u32(d, b, TILE_BUF_WORDS, &hr);
   if (!srv) {
      goto done;
   }
   b_res->stage = "SRV read of B";
   {
      const char *sub = "?";
      if (!tile_run_buf_read(d, rd, srv, TILE_BUF_WORDS, &b_res->data, &hr, &sub)) {
         b_res->stage = sub;
         goto done;
      }
   }
   b_res->words = TILE_BUF_WORDS;
   ok = 1;

done:
   if (!ok) {
      linear_res->hr = hr;
      b_res->hr = hr;
      free(linear_res->data);
      linear_res->data = NULL;
      free(b_res->data);
      b_res->data = NULL;
   }
   free(rb.data);
   if (srv) {
      srv->lpVtbl->Release(srv);
   }
   if (linear) {
      linear->lpVtbl->Release(linear);
   }
   if (pool) {
      pool->lpVtbl->Release(pool);
   }
   if (b) {
      b->lpVtbl->Release(b);
   }
   if (a) {
      a->lpVtbl->Release(a);
   }
   free(src);
   return ok;
}

static void
t_tile_copy_tiles(pdev_t *dut, pdev_t *ref)
{
   tile_dev_t td, tr;
   ID3DBlob *rd = NULL;
   tile_res_t la, lb, ra, rb_res;
   uint32_t *exp = NULL;
   cmp_t r;
   char det[320] = "";
   int ok = 1, ref_ok = 0, ds = 0, rs = 0;

   memset(&la, 0, sizeof(la));
   memset(&lb, 0, sizeof(lb));
   memset(&ra, 0, sizeof(ra));
   memset(&rb_res, 0, sizeof(rb_res));
   if (!tile_gate("tile_copy_tiles", dut, ref, &td, &tr, &ref_ok, det, sizeof(det))) {
      goto done;
   }
   g_step = "tile_copy_tiles compile";
   rd = compile_hlsl(TILE_HLSL_BUF_READ, "tile_buf_read", "cs_5_0");
   if (!rd) {
      test_skip("tile_copy_tiles", "no D3DCompile / shader compile failed, see line above");
      goto done;
   }
   exp = malloc(TILE_BUF_WORDS * sizeof(uint32_t));
   if (!exp) {
      test_fail("tile_copy_tiles", "malloc failed");
      goto done;
   }
   g_step = "tile_copy_tiles dut";
   ds = tile_copy_tiles_side(dut, &td, rd, &la, &lb);
   if (ref_ok) {
      g_step = "tile_copy_tiles ref";
      rs = tile_copy_tiles_side(ref, &tr, rd, &ra, &rb_res);
      if (!rs) {
         printf("    NOTE: tile_copy_tiles ref not run: %s failed hr=0x%08lx\n", rb_res.stage, (unsigned long)rb_res.hr);
         fflush(stdout);
      }
   }
   if (!ds) {
      snprintf(det, sizeof(det), "dut %s failed hr=0x%08lx", la.stage, (unsigned long)la.hr);
      test_fail("tile_copy_tiles", det);
      goto done;
   }

   tile_fill_words(exp, TILE_BUF_WORDS);
   cmp_bytes(la.data, exp, TILE_BUF_WORDS * sizeof(uint32_t), &r);
   if (!r.ok) {
      snprintf(det, sizeof(det), "linear buffer vs expected word %zu: got 0x%08x want 0x%08x", r.pos / 4u, r.got,
               r.want);
      ok = 0;
   }
   if (ok) {
      cmp_bytes(lb.data, exp, TILE_BUF_WORDS * sizeof(uint32_t), &r);
      if (!r.ok) {
         snprintf(det, sizeof(det), "tiled buffer B vs expected word %zu: got 0x%08x want 0x%08x", r.pos / 4u, r.got,
                  r.want);
         ok = 0;
      }
   }
   if (ok && rs) {
      cmp_bytes(la.data, ra.data, TILE_BUF_WORDS * sizeof(uint32_t), &r);
      if (!r.ok) {
         snprintf(det, sizeof(det), "dut linear vs ref word %zu: got 0x%08x want 0x%08x", r.pos / 4u, r.got, r.want);
         ok = 0;
      }
      if (ok) {
         cmp_bytes(lb.data, rb_res.data, TILE_BUF_WORDS * sizeof(uint32_t), &r);
         if (!r.ok) {
            snprintf(det, sizeof(det), "dut tiled B vs ref word %zu: got 0x%08x want 0x%08x", r.pos / 4u, r.got,
                     r.want);
            ok = 0;
         }
      }
   }
   if (ok) {
      if (rs) {
         test_pass("tile_copy_tiles", "CopyTiles both directions via a linear buffer, 262144 bytes identical");
      } else {
         snprintf(det, sizeof(det), "dut only; ref %s failed hr=0x%08lx", rb_res.stage, (unsigned long)rb_res.hr);
         test_pass("tile_copy_tiles", det);
      }
   } else {
      test_fail("tile_copy_tiles", det);
   }
done:
   free(la.data);
   free(lb.data);
   free(ra.data);
   free(rb_res.data);
   free(exp);
   if (rd) {
      rd->lpVtbl->Release(rd);
   }
   tile_release(&tr);
   tile_release(&td);
}

/* ---- tile_copy_mappings ---------------------------------------------------------------------------- */

/* 一边：A 映射 4 块并写入图样；B 用 CopyTileMappings 复制 A 的映射；先经 A 读一遍，
 * 再在 A→B 上加 TiledResourceBarrier，最后经 B 读一遍。两份读回都要等于图样。 */
static int
tile_copy_mappings_side(pdev_t *d, tile_dev_t *t, ID3DBlob *rd, tile_res_t *a_res, tile_res_t *b_res)
{
   ID3D11Buffer *a = NULL, *b = NULL, *pool = NULL;
   ID3D11ShaderResourceView *asrv = NULL, *bsrv = NULL;
   uint32_t *src = NULL;
   D3D11_TILED_RESOURCE_COORDINATE coord;
   D3D11_TILE_REGION_SIZE region;
   HRESULT hr = S_OK;
   const char *stage = "CreateBuffer(tiled A)";
   int ok = 0;

   memset(a_res, 0, sizeof(*a_res));
   memset(b_res, 0, sizeof(*b_res));
   a_res->stage = stage;
   b_res->stage = stage;
   a = tile_mk_tiled_buf(d, TILE_RES_TILES * TILE_BYTES, D3D11_BIND_SHADER_RESOURCE, &hr);
   if (!a) {
      goto done;
   }
   b_res->stage = "CreateBuffer(tiled B)";
   b = tile_mk_tiled_buf(d, TILE_RES_TILES * TILE_BYTES, D3D11_BIND_SHADER_RESOURCE, &hr);
   if (!b) {
      goto done;
   }
   b_res->stage = "CreateBuffer(tile pool)";
   pool = tile_mk_pool(d, TILE_RES_TILES * (UINT64)TILE_BYTES, &hr);
   if (!pool) {
      goto done;
   }
   b_res->stage = "UpdateTileMappings(A)";
   hr = tile_map_run(t, (ID3D11Resource *)a, TILE_RES_TILES, pool, 0u);
   if (FAILED(hr)) {
      goto done;
   }

   b_res->stage = "UpdateTiles(A)";
   src = malloc(TILE_RES_TILES * TILE_BYTES);
   if (!src) {
      hr = E_OUTOFMEMORY;
      goto done;
   }
   tile_fill_words(src, TILE_BUF_WORDS);
   memset(&coord, 0, sizeof(coord));
   memset(&region, 0, sizeof(region));
   region.NumTiles = TILE_RES_TILES;
   t->ctx2->lpVtbl->UpdateTiles(t->ctx2, (ID3D11Resource *)a, &coord, &region, src, 0);

   b_res->stage = "CreateShaderResourceView(A)";
   asrv = tile_mk_srv_u32(d, a, TILE_BUF_WORDS, &hr);
   if (!asrv) {
      goto done;
   }
   b_res->stage = "SRV read of A";
   {
      const char *sub = "?";
      if (!tile_run_buf_read(d, rd, asrv, TILE_BUF_WORDS, &a_res->data, &hr, &sub)) {
         a_res->stage = sub;
         goto done;
      }
   }
   a_res->words = TILE_BUF_WORDS;

   b_res->stage = "CopyTileMappings(A -> B)";
   {
      D3D11_TILED_RESOURCE_COORDINATE dst;
      D3D11_TILED_RESOURCE_COORDINATE src_coord;
      memset(&dst, 0, sizeof(dst));
      memset(&src_coord, 0, sizeof(src_coord));
      hr = t->ctx2->lpVtbl->CopyTileMappings(t->ctx2, (ID3D11Resource *)b, &dst, (ID3D11Resource *)a, &src_coord,
                                             &region, 0u);
      if (FAILED(hr)) {
         goto done;
      }
   }
   /* 同一池块换了资源来读：按规格 5.9.3.5 在 A 的写与 B 的读之间加屏障。 */
   b_res->stage = "TiledResourceBarrier(A, B)";
   t->ctx2->lpVtbl->TiledResourceBarrier(t->ctx2, (ID3D11DeviceChild *)a, (ID3D11DeviceChild *)b);

   b_res->stage = "CreateShaderResourceView(B)";
   bsrv = tile_mk_srv_u32(d, b, TILE_BUF_WORDS, &hr);
   if (!bsrv) {
      goto done;
   }
   b_res->stage = "SRV read of B";
   {
      const char *sub = "?";
      if (!tile_run_buf_read(d, rd, bsrv, TILE_BUF_WORDS, &b_res->data, &hr, &sub)) {
         b_res->stage = sub;
         goto done;
      }
   }
   b_res->words = TILE_BUF_WORDS;
   ok = 1;

done:
   if (!ok) {
      a_res->hr = hr;
      b_res->hr = hr;
      free(a_res->data);
      a_res->data = NULL;
      free(b_res->data);
      b_res->data = NULL;
   }
   if (bsrv) {
      bsrv->lpVtbl->Release(bsrv);
   }
   if (asrv) {
      asrv->lpVtbl->Release(asrv);
   }
   if (pool) {
      pool->lpVtbl->Release(pool);
   }
   if (b) {
      b->lpVtbl->Release(b);
   }
   if (a) {
      a->lpVtbl->Release(a);
   }
   free(src);
   return ok;
}

static void
t_tile_copy_mappings(pdev_t *dut, pdev_t *ref)
{
   tile_dev_t td, tr;
   ID3DBlob *rd = NULL;
   tile_res_t da, db, ra, rb_res;
   uint32_t *exp = NULL;
   cmp_t r;
   char det[320] = "";
   int ok = 1, ref_ok = 0, ds = 0, rs = 0;

   memset(&da, 0, sizeof(da));
   memset(&db, 0, sizeof(db));
   memset(&ra, 0, sizeof(ra));
   memset(&rb_res, 0, sizeof(rb_res));
   if (!tile_gate("tile_copy_mappings", dut, ref, &td, &tr, &ref_ok, det, sizeof(det))) {
      goto done;
   }
   g_step = "tile_copy_mappings compile";
   rd = compile_hlsl(TILE_HLSL_BUF_READ, "tile_buf_read", "cs_5_0");
   if (!rd) {
      test_skip("tile_copy_mappings", "no D3DCompile / shader compile failed, see line above");
      goto done;
   }
   exp = malloc(TILE_BUF_WORDS * sizeof(uint32_t));
   if (!exp) {
      test_fail("tile_copy_mappings", "malloc failed");
      goto done;
   }
   g_step = "tile_copy_mappings dut";
   ds = tile_copy_mappings_side(dut, &td, rd, &da, &db);
   if (ref_ok) {
      g_step = "tile_copy_mappings ref";
      rs = tile_copy_mappings_side(ref, &tr, rd, &ra, &rb_res);
      if (!rs) {
         printf("    NOTE: tile_copy_mappings ref not run: %s failed hr=0x%08lx\n", rb_res.stage, (unsigned long)rb_res.hr);
         fflush(stdout);
      }
   }
   if (!ds) {
      snprintf(det, sizeof(det), "dut %s failed hr=0x%08lx", da.stage, (unsigned long)da.hr);
      test_fail("tile_copy_mappings", det);
      goto done;
   }

   tile_fill_words(exp, TILE_BUF_WORDS);
   cmp_bytes(da.data, exp, TILE_BUF_WORDS * sizeof(uint32_t), &r);
   if (!r.ok) {
      snprintf(det, sizeof(det), "A vs expected word %zu: got 0x%08x want 0x%08x", r.pos / 4u, r.got, r.want);
      ok = 0;
   }
   if (ok) {
      cmp_bytes(db.data, exp, TILE_BUF_WORDS * sizeof(uint32_t), &r);
      if (!r.ok) {
         snprintf(det, sizeof(det), "B vs expected word %zu: got 0x%08x want 0x%08x", r.pos / 4u, r.got, r.want);
         ok = 0;
      }
   }
   if (ok) {
      cmp_bytes(da.data, db.data, TILE_BUF_WORDS * sizeof(uint32_t), &r);
      if (!r.ok) {
         snprintf(det, sizeof(det), "A vs B word %zu: got 0x%08x want 0x%08x", r.pos / 4u, r.got, r.want);
         ok = 0;
      }
   }
   if (ok && rs) {
      cmp_bytes(da.data, ra.data, TILE_BUF_WORDS * sizeof(uint32_t), &r);
      if (!r.ok) {
         snprintf(det, sizeof(det), "dut A vs ref word %zu: got 0x%08x want 0x%08x", r.pos / 4u, r.got, r.want);
         ok = 0;
      }
      if (ok) {
         cmp_bytes(db.data, rb_res.data, TILE_BUF_WORDS * sizeof(uint32_t), &r);
         if (!r.ok) {
            snprintf(det, sizeof(det), "dut B vs ref word %zu: got 0x%08x want 0x%08x", r.pos / 4u, r.got, r.want);
            ok = 0;
         }
      }
   }
   if (ok) {
      if (rs) {
         test_pass("tile_copy_mappings", "CopyTileMappings A to B, barrier then read via B, 262144 bytes identical");
      } else {
         snprintf(det, sizeof(det), "dut only; ref %s failed hr=0x%08lx", rb_res.stage, (unsigned long)rb_res.hr);
         test_pass("tile_copy_mappings", det);
      }
   } else {
      test_fail("tile_copy_mappings", det);
   }
done:
   free(da.data);
   free(db.data);
   free(ra.data);
   free(rb_res.data);
   free(exp);
   if (rd) {
      rd->lpVtbl->Release(rd);
   }
   tile_release(&tr);
   tile_release(&td);
}

/* ---- 这六项的建资源、绘制与读回辅助 -------------------------------------------------------------- */

#define TILE_ALIAS_TILES 4u
#define TILE_ALIAS_WORDS (TILE_ALIAS_TILES * (TILE_BYTES / 4u))
#define TILE_RESIZE_TILES 2u
#define TILE_RESIZE_WORDS (TILE_RESIZE_TILES * (TILE_BYTES / 4u))
#define TILE_R32_W 128u
#define TILE_R32_H 128u
#define TILE_R32_WORDS (TILE_R32_W * TILE_R32_H)

/* 与 tile_word 同一算式加一个盐：同一项里有几份缓冲时，盐让读错的缓冲一眼能看出来。 */
static void
tile_fill_words_salt(uint32_t *p, unsigned words, uint32_t salt)
{
   for (unsigned i = 0; i < words; i++) {
      p[i] = tile_word(i) + salt;
   }
}

/* 建任意二维平铺纹理：新子测试要用多个 mip、4 个采样与 GENERATE_MIPS 杂项。 */
static ID3D11Texture2D *
tile_mk_tiled_tex_ex(pdev_t *d, UINT w, UINT h, UINT mips, DXGI_FORMAT fmt, UINT bind, UINT misc, UINT samples,
                     HRESULT *err)
{
   D3D11_TEXTURE2D_DESC td;
   memset(&td, 0, sizeof(td));
   td.Width = w;
   td.Height = h;
   td.MipLevels = mips;
   td.ArraySize = 1;
   td.Format = fmt;
   td.SampleDesc.Count = samples;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = bind;
   td.MiscFlags = misc;
   ID3D11Texture2D *tex = NULL;
   *err = d->dev->lpVtbl->CreateTexture2D(d->dev, &td, NULL, &tex);
   if (FAILED(*err)) {
      return NULL;
   }
   return tex;
}

/* 单采样、无绑定标志的普通二维纹理：4 倍目标的解析结果落在这里，再走公共读回。 */
static ID3D11Texture2D *
tile_mk_plain_tex(pdev_t *d, UINT w, UINT h, DXGI_FORMAT fmt, HRESULT *err)
{
   D3D11_TEXTURE2D_DESC td;
   memset(&td, 0, sizeof(td));
   td.Width = w;
   td.Height = h;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = fmt;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = D3D11_BIND_RENDER_TARGET;
   ID3D11Texture2D *tex = NULL;
   *err = d->dev->lpVtbl->CreateTexture2D(d->dev, &td, NULL, &tex);
   if (FAILED(*err)) {
      return NULL;
   }
   return tex;
}

static ID3D11RenderTargetView *
tile_mk_rtv(pdev_t *d, ID3D11Texture2D *tex, HRESULT *err)
{
   ID3D11RenderTargetView *rtv = NULL;
   *err = d->dev->lpVtbl->CreateRenderTargetView(d->dev, (ID3D11Resource *)tex, NULL, &rtv);
   if (FAILED(*err)) {
      return NULL;
   }
   return rtv;
}

/* mip 视图：mips 为 1 时读一级，为全部级数时给 GenerateMips 用。 */
static ID3D11ShaderResourceView *
tile_mk_srv_mip(pdev_t *d, ID3D11Texture2D *tex, DXGI_FORMAT fmt, UINT mip, UINT mips, HRESULT *err)
{
   D3D11_SHADER_RESOURCE_VIEW_DESC sd;
   memset(&sd, 0, sizeof(sd));
   sd.Format = fmt;
   sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
   sd.Texture2D.MostDetailedMip = mip;
   sd.Texture2D.MipLevels = mips;
   ID3D11ShaderResourceView *srv = NULL;
   *err = d->dev->lpVtbl->CreateShaderResourceView(d->dev, (ID3D11Resource *)tex, &sd, &srv);
   if (FAILED(*err)) {
      return NULL;
   }
   return srv;
}

static ID3D11UnorderedAccessView *
tile_mk_uav_tex(pdev_t *d, ID3D11Texture2D *tex, DXGI_FORMAT fmt, HRESULT *err)
{
   D3D11_UNORDERED_ACCESS_VIEW_DESC ud;
   memset(&ud, 0, sizeof(ud));
   ud.Format = fmt;
   ud.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2D;
   ud.Texture2D.MipSlice = 0;
   ID3D11UnorderedAccessView *uav = NULL;
   *err = d->dev->lpVtbl->CreateUnorderedAccessView(d->dev, (ID3D11Resource *)tex, &ud, &uav);
   if (FAILED(*err)) {
      return NULL;
   }
   return uav;
}

/* 更新一块范围：bUseBox 为假，NumTiles 从坐标起按 x、y、z、mip 顺序连续走过。写 mip 0 的 16 块与
 * 写一块都用这个入口；带打包 mip 的资源也要求 bUseBox 为假（规格 5.9.3.1）。 */
static void
tile_update_run_at(tile_dev_t *t, ID3D11Resource *res, UINT left, UINT ntiles, const void *src)
{
   D3D11_TILED_RESOURCE_COORDINATE coord;
   D3D11_TILE_REGION_SIZE region;
   memset(&coord, 0, sizeof(coord));
   memset(&region, 0, sizeof(region));
   coord.X = left;
   region.NumTiles = ntiles;
   region.bUseBox = FALSE;
   t->ctx2->lpVtbl->UpdateTiles(t->ctx2, res, &coord, &region, src, 0);
}

/* 把资源的一块改映射到池里的一块。纹理的坐标以块为单位，Left=Top=0 就是第一块。 */
static HRESULT
tile_map_one(tile_dev_t *t, ID3D11Resource *res, UINT res_left, ID3D11Buffer *pool, UINT pool_start)
{
   D3D11_TILED_RESOURCE_COORDINATE coord;
   D3D11_TILE_REGION_SIZE region;
   UINT start = pool_start;
   memset(&coord, 0, sizeof(coord));
   memset(&region, 0, sizeof(region));
   coord.X = res_left;
   region.NumTiles = 1;
   region.bUseBox = FALSE;
   return t->ctx2->lpVtbl->UpdateTileMappings(t->ctx2, res, 1, &coord, &region, pool, 1, NULL, &start, NULL, 0);
}

/* 建 VS/PS/光栅状态并画一次三个顶点的三角形。画完解绑渲染目标与两个着色阶段：后面同一资源要当
 * UAV 或 SRV 用时，运行时才不会把它仍当作渲染目标（电脑实测未解绑时 UAV 写入不落地）。 */
static int
tile_draw3(pdev_t *d, ID3D11RenderTargetView *rtv, UINT w, UINT h, ID3DBlob *vsb, ID3DBlob *psb, HRESULT *err,
           const char **stage)
{
   ID3D11VertexShader *vs = NULL;
   ID3D11PixelShader *ps = NULL;
   ID3D11RasterizerState *rs = NULL;
   int ok = 0;

   *stage = "CreateVertexShader";
   *err = d->dev->lpVtbl->CreateVertexShader(d->dev, vsb->lpVtbl->GetBufferPointer(vsb),
                                             vsb->lpVtbl->GetBufferSize(vsb), NULL, &vs);
   if (FAILED(*err)) {
      goto done;
   }
   *stage = "CreatePixelShader";
   *err = d->dev->lpVtbl->CreatePixelShader(d->dev, psb->lpVtbl->GetBufferPointer(psb),
                                            psb->lpVtbl->GetBufferSize(psb), NULL, &ps);
   if (FAILED(*err)) {
      goto done;
   }
   *stage = "CreateRasterizerState";
   D3D11_RASTERIZER_DESC rd;
   memset(&rd, 0, sizeof(rd));
   rd.FillMode = D3D11_FILL_SOLID;
   rd.CullMode = D3D11_CULL_NONE;
   rd.DepthClipEnable = TRUE;
   *err = d->dev->lpVtbl->CreateRasterizerState(d->dev, &rd, &rs);
   if (FAILED(*err)) {
      goto done;
   }
   *stage = "Draw";
   D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)w, (float)h, 0.0f, 1.0f };
   d->ctx->lpVtbl->RSSetState(d->ctx, rs);
   d->ctx->lpVtbl->RSSetViewports(d->ctx, 1, &vp);
   d->ctx->lpVtbl->OMSetRenderTargets(d->ctx, 1, &rtv, NULL);
   d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   d->ctx->lpVtbl->VSSetShader(d->ctx, vs, NULL, 0);
   d->ctx->lpVtbl->PSSetShader(d->ctx, ps, NULL, 0);
   d->ctx->lpVtbl->Draw(d->ctx, 3, 0);
   d->ctx->lpVtbl->OMSetRenderTargets(d->ctx, 0, NULL, NULL);
   d->ctx->lpVtbl->VSSetShader(d->ctx, NULL, NULL, 0);
   d->ctx->lpVtbl->PSSetShader(d->ctx, NULL, NULL, 0);
   ok = 1;

done:
   if (rs) {
      rs->lpVtbl->Release(rs);
   }
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   return ok;
}

/* 经 SRV 读平铺缓冲的一份资源。失败时 r->stage 写明哪一步。 */
static int
tile_read_words(pdev_t *d, ID3DBlob *rd, ID3D11Buffer *buf, UINT words, tile_res_t *r)
{
   ID3D11ShaderResourceView *srv = NULL;
   const char *sub = "?";
   HRESULT hr = S_OK;

   r->stage = "CreateShaderResourceView";
   srv = tile_mk_srv_u32(d, buf, words, &hr);
   if (!srv) {
      r->hr = hr;
      return 0;
   }
   if (!tile_run_buf_read(d, rd, srv, words, &r->data, &hr, &sub)) {
      r->stage = sub;
      r->hr = hr;
      srv->lpVtbl->Release(srv);
      return 0;
   }
   srv->lpVtbl->Release(srv);
   r->words = words;
   return 1;
}

/* 经 SRV 读平铺纹理的一级 mip。elem_bytes 是每个像素在输出里的字节数：UNORM 读回是 4 个 32 位字
 * （16），R32_UINT 是 1 个（4）。着色器里的宽度与高度用常量缓冲传进去，同一份着色器可以读各级 mip；
 * 着色器按宽高跳过 mip 之外的线程，原因见 TILE_HLSL_TEX_UNORM_READ 前的注释。 */
static int
tile_cs_tex_read(pdev_t *d, ID3DBlob *blob, ID3D11Texture2D *tex, DXGI_FORMAT fmt, UINT mip, UINT w, UINT h,
                 UINT elem_bytes, uint32_t **out, UINT *out_words, HRESULT *hr, const char **stage)
{
   ID3D11ShaderResourceView *srv = NULL;
   ID3D11Buffer *ob = NULL, *cb = NULL;
   ID3D11UnorderedAccessView *uav = NULL;
   ID3D11ComputeShader *cs = NULL;
   uint32_t cbuf[4] = { w, h, 0u, 0u };
   rb_t rb;
   int ok = 0;

   memset(&rb, 0, sizeof(rb));
   *out = NULL;
   *out_words = 0;
   *stage = "CreateShaderResourceView(mip)";
   srv = tile_mk_srv_mip(d, tex, fmt, mip, 1, hr);
   if (!srv) {
      goto done;
   }
   *stage = "CreateBuffer(output)";
   ob = mk_buffer(d, w * h * elem_bytes, D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED,
                  elem_bytes, NULL, hr);
   if (!ob) {
      goto done;
   }
   *stage = "CreateUnorderedAccessView(output)";
   uav = mk_uav_struct(d, ob, w * h, hr);
   if (!uav) {
      goto done;
   }
   *stage = "CreateBuffer(width constant)";
   cb = mk_buffer(d, 16, D3D11_BIND_CONSTANT_BUFFER, 0, 0, cbuf, hr);
   if (!cb) {
      goto done;
   }
   *stage = "CreateComputeShader";
   cs = mk_cs(d, blob, hr);
   if (!cs) {
      goto done;
   }
   *stage = "Dispatch";
   d->ctx->lpVtbl->CSSetShaderResources(d->ctx, 0, 1, &srv);
   d->ctx->lpVtbl->CSSetUnorderedAccessViews(d->ctx, 0, 1, &uav, NULL);
   d->ctx->lpVtbl->CSSetConstantBuffers(d->ctx, 0, 1, &cb);
   d->ctx->lpVtbl->CSSetShader(d->ctx, cs, NULL, 0);
   d->ctx->lpVtbl->Dispatch(d->ctx, (w + 15u) / 16u, (h + 15u) / 16u, 1);
   cs_unbind_all(d);
   *stage = "readback";
   if (!readback_buffer(d->dev, d->ctx, ob, &rb, hr)) {
      goto done;
   }
   *out = (uint32_t *)rb.data;
   *out_words = (w * h * elem_bytes) / 4u;
   rb.data = NULL;
   ok = 1;

done:
   free(rb.data);
   if (cs) {
      cs->lpVtbl->Release(cs);
   }
   if (cb) {
      cb->lpVtbl->Release(cb);
   }
   if (uav) {
      uav->lpVtbl->Release(uav);
   }
   if (ob) {
      ob->lpVtbl->Release(ob);
   }
   if (srv) {
      srv->lpVtbl->Release(srv);
   }
   return ok;
}

/* ---- 这六项用到的着色器 -------------------------------------------------------------------------- */

/* 右半幅三角形：覆盖 NDC x ≥ 0 的部分。128 宽的像素中心在 x≥0.5 的列全在内部、x<0.5 的列全在外部，
 * 分界线上没有像素中心，因此期望图按列号判。 */
#define TILE_HLSL_VS_RIGHT                                                                                            \
   "float4 tile_vs_right(uint id : SV_VertexID) : SV_Position {\n"                                                    \
   "  float2 v = float2(id == 0 ? 0.0f : (id == 1 ? 2.0f : 0.0f), id == 1 ? -1.0f : (id == 2 ? 3.0f : -1.0f));\n"   \
   "  return float4(v, 0.0f, 1.0f);\n"                                                                                \
   "}\n"

#define TILE_HLSL_PS_U32_A                                                                                            \
   "uint tile_ps_u32_a(float4 p : SV_Position) : SV_Target {\n"                                                      \
   "  return 0x55667788u;\n"                                                                                          \
   "}\n"

#define TILE_HLSL_PS_U32_B                                                                                            \
   "uint tile_ps_u32_b(float4 p : SV_Position) : SV_Target {\n"                                                      \
   "  return 0x11223344u;\n"                                                                                          \
   "}\n"

#define TILE_HLSL_PS_COLOR                                                                                            \
   "float4 tile_ps_color(float4 p : SV_Position) : SV_Target {\n"                                                    \
   "  return float4(0.25f, 0.5f, 0.75f, 1.0f);\n"                                                                    \
   "}\n"

/* UAV 补丁：左上 16×16 个纹素写成固定值。它与右半幅的绘制落在不同的区域，期望图能区分两者有没有
 * 按调用次序落地。 */
#define TILE_HLSL_UAV_PATCH                                                                                           \
   "RWTexture2D<uint> g_uav : register(u0);\n"                                                                        \
   "[numthreads(16,16,1)]\n"                                                                                          \
   "void tile_uav_patch(uint3 id : SV_DispatchThreadID) {\n"                                                         \
   "  if (id.x < 16u && id.y < 16u) g_uav[id.xy] = 0xAABBCCDDu;\n"                                                   \
   "}\n"

/* 逐像素读纹理：宽度与高度由常量缓冲给，输出按紧凑行主序。UNORM 乘满量程加 0.5 取回 8 位码，避免两边
 * 的浮点尾数差被当成颜色差。
 *
 * 线程组是 16×16，宽或高小于 16 的 mip（512×512 链的第 6～9 级，8×8 到 1×1）在组内有落在 mip 之外的
 * 线程。这些线程不能写输出：线程 (x, y) 在 x ≥ 宽时计算的下标 y×宽 + x 与像素 (x − 宽, y + 1) 的下标
 * 相同，而它的 Load 越界、按规格读回 0。两个线程写同一个元素，同一次派发内的先后没有定义，结果取决于
 * 执行次序：WARP 按线程号顺序执行，后写的总是 mip 内的线程；GPU 上可能是越界线程的 0 留下。因此宽高
 * 都传进着色器，mip 之外的线程直接返回。 */
#define TILE_HLSL_TEX_UNORM_READ                                                                                      \
   "Texture2D<float4> g_tex : register(t0);\n"                                                                        \
   "RWStructuredBuffer<uint4> g_out : register(u0);\n"                                                                \
   "cbuffer C : register(b0) { uint g_w; uint g_h; };\n"                                                              \
   "[numthreads(16,16,1)]\n"                                                                                          \
   "void tile_tex_unorm_read(uint3 id : SV_DispatchThreadID) {\n"                                                    \
   "  if (id.x >= g_w || id.y >= g_h) return;\n"                                                                      \
   "  float4 c = g_tex.Load(int3((int)id.x, (int)id.y, 0));\n"                                                        \
   "  g_out[id.y * g_w + id.x] = uint4((uint)(c.x * 255.0 + 0.5), (uint)(c.y * 255.0 + 0.5),\n"                       \
   "                                    (uint)(c.z * 255.0 + 0.5), (uint)(c.w * 255.0 + 0.5));\n"                     \
   "}\n"

/* 同上，读 R32_UINT；mip 之外的线程同样直接返回。 */
#define TILE_HLSL_TEX_U32_READ                                                                                        \
   "Texture2D<uint> g_tex : register(t0);\n"                                                                          \
   "RWStructuredBuffer<uint> g_out : register(u0);\n"                                                                 \
   "cbuffer C : register(b0) { uint g_w; uint g_h; };\n"                                                              \
   "[numthreads(16,16,1)]\n"                                                                                          \
   "void tile_tex_u32_read(uint3 id : SV_DispatchThreadID) {\n"                                                       \
   "  if (id.x >= g_w || id.y >= g_h) return;\n"                                                                      \
   "  g_out[id.y * g_w + id.x] = g_tex.Load(int3((int)id.x, (int)id.y, 0));\n"                                        \
   "}\n"

/* ---- tile_alias ------------------------------------------------------------------------------------ */

/* 一块平铺缓冲 4 块，池 2 块：资源块 0、1 都映到池块 0，资源块 2、3 用 REUSE_SINGLE_TILE 映到池块 1。
 * 先用 UpdateTiles 经资源块 0 写池块 0、经资源块 2 写池块 1，再经 SRV 读全部四块。两块别名应给出同一份
 * 内容；读回值不与池块位置相关。 */
static int
tile_alias_side(pdev_t *d, tile_dev_t *t, ID3DBlob *rd, tile_res_t *res)
{
   ID3D11Buffer *buf = NULL, *pool = NULL;
   static const UINT flags[3] = { 0u, 0u, D3D11_TILE_RANGE_REUSE_SINGLE_TILE };
   static const UINT starts[3] = { 0u, 0u, 1u };
   static const UINT counts[3] = { 1u, 1u, TILE_ALIAS_TILES - 2u };
   D3D11_TILED_RESOURCE_COORDINATE coord;
   D3D11_TILE_REGION_SIZE region;
   HRESULT hr = S_OK;
   const char *stage = "CreateBuffer(tiled)";
   uint32_t *packed = NULL;
   int ok = 0;

   memset(res, 0, sizeof(*res));
   res->stage = stage;
   buf = tile_mk_tiled_buf(d, TILE_ALIAS_TILES * TILE_BYTES, D3D11_BIND_SHADER_RESOURCE, &hr);
   if (!buf) {
      goto done;
   }
   res->stage = "CreateBuffer(tile pool)";
   pool = tile_mk_pool(d, 2u * (UINT64)TILE_BYTES, &hr);
   if (!pool) {
      goto done;
   }
   res->stage = "UpdateTileMappings(tile 0,1 -> pool 0; REUSE_SINGLE_TILE tile 2,3 -> pool 1)";
   memset(&coord, 0, sizeof(coord));
   memset(&region, 0, sizeof(region));
   region.NumTiles = TILE_ALIAS_TILES;
   region.bUseBox = FALSE;
   hr = t->ctx2->lpVtbl->UpdateTileMappings(t->ctx2, (ID3D11Resource *)buf, 1, &coord, &region, pool, 3, flags,
                                            starts, counts, 0);
   if (FAILED(hr)) {
      goto done;
   }

   res->stage = "UpdateTiles(tile 0)";
   packed = malloc(TILE_BYTES);
   if (!packed) {
      hr = E_OUTOFMEMORY;
      goto done;
   }
   tile_fill_words_salt(packed, TILE_BYTES / 4u, 0u);
   tile_update_run_at(t, (ID3D11Resource *)buf, 0u, 1u, packed);
   res->stage = "UpdateTiles(tile 2)";
   tile_fill_words_salt(packed, TILE_BYTES / 4u, 0x11111111u);
   tile_update_run_at(t, (ID3D11Resource *)buf, 2u, 1u, packed);

   if (!tile_read_words(d, rd, buf, TILE_ALIAS_WORDS, res)) {
      hr = res->hr;
      goto done;
   }
   ok = 1;

done:
   if (!ok) {
      res->hr = hr;
      free(res->data);
      res->data = NULL;
   }
   free(packed);
   if (pool) {
      pool->lpVtbl->Release(pool);
   }
   if (buf) {
      buf->lpVtbl->Release(buf);
   }
   return ok;
}

/* 期望值：前两块都读池块 0，内容是同一份盐 0 的图样；后两块都读池块 1，是同一份盐
 * 0x11111111 的图样。别名下两个资源块各自从块内第 0 个字开始，因此不能按资源里的全局字序号排。 */
static void
tile_alias_expected(uint32_t *out)
{
   const unsigned tile_words = TILE_BYTES / 4u;
   tile_fill_words_salt(out, tile_words, 0u);
   memcpy(out + tile_words, out, tile_words * sizeof(uint32_t));
   tile_fill_words_salt(out + 2u * tile_words, tile_words, 0x11111111u);
   memcpy(out + 3u * tile_words, out + 2u * tile_words, tile_words * sizeof(uint32_t));
}

static void
t_tile_alias(pdev_t *dut, pdev_t *ref)
{
   tile_dev_t td, tr;
   ID3DBlob *rd = NULL;
   tile_res_t da, ra;
   uint32_t *exp = NULL;
   cmp_t r;
   char det[320] = "";
   int ok = 1, ref_ok = 0, ds = 0, rs = 0;

   memset(&da, 0, sizeof(da));
   memset(&ra, 0, sizeof(ra));
   if (!tile_gate("tile_alias", dut, ref, &td, &tr, &ref_ok, det, sizeof(det))) {
      goto done;
   }
   g_step = "tile_alias compile";
   rd = compile_hlsl(TILE_HLSL_BUF_READ, "tile_buf_read", "cs_5_0");
   if (!rd) {
      test_skip("tile_alias", "no D3DCompile / shader compile failed, see line above");
      goto done;
   }
   exp = malloc(TILE_ALIAS_WORDS * sizeof(uint32_t));
   if (!exp) {
      test_fail("tile_alias", "malloc failed");
      goto done;
   }
   tile_alias_expected(exp);

   g_step = "tile_alias dut";
   ds = tile_alias_side(dut, &td, rd, &da);
   if (ref_ok) {
      g_step = "tile_alias ref";
      rs = tile_alias_side(ref, &tr, rd, &ra);
      if (!rs) {
         printf("    NOTE: tile_alias ref not run: %s failed hr=0x%08lx\n", ra.stage, (unsigned long)ra.hr);
         fflush(stdout);
      }
   }
   if (!ds) {
      snprintf(det, sizeof(det), "dut %s failed hr=0x%08lx", da.stage, (unsigned long)da.hr);
      test_fail("tile_alias", det);
      goto done;
   }

   cmp_bytes(da.data, exp, TILE_ALIAS_WORDS * sizeof(uint32_t), &r);
   if (!r.ok) {
      snprintf(det, sizeof(det), "dut vs expected word %zu: got 0x%08x want 0x%08x", r.pos / 4u, r.got, r.want);
      ok = 0;
   }
   if (ok && rs) {
      cmp_bytes(da.data, ra.data, TILE_ALIAS_WORDS * sizeof(uint32_t), &r);
      if (!r.ok) {
         snprintf(det, sizeof(det), "dut vs ref word %zu: got 0x%08x want 0x%08x", r.pos / 4u, r.got, r.want);
         ok = 0;
      }
   }
   if (ok) {
      if (rs) {
         test_pass("tile_alias", "one pool tile mapped twice and a REUSE_SINGLE_TILE range, 4 tiles identical");
      } else {
         tile_ref_only_reason(&tr, &ra, det, sizeof(det));
         test_pass("tile_alias", det);
      }
   } else {
      test_fail("tile_alias", det);
   }
done:
   free(da.data);
   free(ra.data);
   free(exp);
   if (rd) {
      rd->lpVtbl->Release(rd);
   }
   tile_release(&tr);
   tile_release(&td);
}

/* ---- tile_resize ----------------------------------------------------------------------------------- */

/* 池从 4 块长到 8 块后映射 B，缩回 4 块后 B 的映射在池尾之外仍按规格 5.9.2.2.2 保持可读；再长回 8 块并
 * 映射 C。三个阶段的读回都要等于各自的图样。 */
static int
tile_resize_side(pdev_t *d, tile_dev_t *t, ID3DBlob *rd, tile_res_t out[5])
{
   ID3D11Buffer *a = NULL, *b = NULL, *c = NULL, *pool = NULL;
   uint32_t *src = NULL;
   static const uint32_t salts[3] = { 0x11111111u, 0x22222222u, 0x33333333u };
   HRESULT hr = S_OK;
   const char *stage = "CreateBuffer(tile pool)";
   int ok = 0;

   for (int i = 0; i < 5; i++) {
      memset(&out[i], 0, sizeof(out[i]));
   }
   out[0].stage = stage;
   pool = tile_mk_pool(d, 4u * (UINT64)TILE_BYTES, &hr);
   if (!pool) {
      goto done;
   }
   out[0].stage = "CreateBuffer(tiled A)";
   a = tile_mk_tiled_buf(d, TILE_RESIZE_TILES * TILE_BYTES, D3D11_BIND_SHADER_RESOURCE, &hr);
   if (!a) {
      goto done;
   }
   out[0].stage = "UpdateTileMappings(A)";
   hr = tile_map_run(t, (ID3D11Resource *)a, TILE_RESIZE_TILES, pool, 0u);
   if (FAILED(hr)) {
      goto done;
   }
   src = malloc(TILE_RESIZE_TILES * TILE_BYTES);
   if (!src) {
      hr = E_OUTOFMEMORY;
      goto done;
   }
   out[0].stage = "UpdateTiles(A)";
   tile_fill_words_salt(src, TILE_RESIZE_WORDS, salts[0]);
   tile_update_run_at(t, (ID3D11Resource *)a, 0u, TILE_RESIZE_TILES, src);

   out[0].stage = "ResizeTilePool(grow 8)";
   hr = t->ctx2->lpVtbl->ResizeTilePool(t->ctx2, pool, 8u * (UINT64)TILE_BYTES);
   if (FAILED(hr)) {
      goto done;
   }
   out[0].stage = "CreateBuffer(tiled B)";
   b = tile_mk_tiled_buf(d, TILE_RESIZE_TILES * TILE_BYTES, D3D11_BIND_SHADER_RESOURCE, &hr);
   if (!b) {
      goto done;
   }
   out[0].stage = "UpdateTileMappings(B)";
   hr = tile_map_run(t, (ID3D11Resource *)b, TILE_RESIZE_TILES, pool, 4u);
   if (FAILED(hr)) {
      goto done;
   }
   out[0].stage = "UpdateTiles(B)";
   tile_fill_words_salt(src, TILE_RESIZE_WORDS, salts[1]);
   tile_update_run_at(t, (ID3D11Resource *)b, 0u, TILE_RESIZE_TILES, src);

   out[0].stage = "ResizeTilePool(shrink 4)";
   hr = t->ctx2->lpVtbl->ResizeTilePool(t->ctx2, pool, 4u * (UINT64)TILE_BYTES);
   if (FAILED(hr)) {
      goto done;
   }
   out[0].stage = "read A after shrink";
   if (!tile_read_words(d, rd, a, TILE_RESIZE_WORDS, &out[0])) {
      hr = out[0].hr;
      goto done;
   }
   out[1].stage = "read B after shrink";
   if (!tile_read_words(d, rd, b, TILE_RESIZE_WORDS, &out[1])) {
      out[0].stage = out[1].stage;
      hr = out[1].hr;
      goto done;
   }

   out[0].stage = "ResizeTilePool(grow 8 again)";
   hr = t->ctx2->lpVtbl->ResizeTilePool(t->ctx2, pool, 8u * (UINT64)TILE_BYTES);
   if (FAILED(hr)) {
      goto done;
   }
   out[0].stage = "CreateBuffer(tiled C)";
   c = tile_mk_tiled_buf(d, TILE_RESIZE_TILES * TILE_BYTES, D3D11_BIND_SHADER_RESOURCE, &hr);
   if (!c) {
      goto done;
   }
   out[0].stage = "UpdateTileMappings(C)";
   hr = tile_map_run(t, (ID3D11Resource *)c, TILE_RESIZE_TILES, pool, 6u);
   if (FAILED(hr)) {
      goto done;
   }
   out[0].stage = "UpdateTiles(C)";
   tile_fill_words_salt(src, TILE_RESIZE_WORDS, salts[2]);
   tile_update_run_at(t, (ID3D11Resource *)c, 0u, TILE_RESIZE_TILES, src);

   out[2].stage = "read A after regrow";
   if (!tile_read_words(d, rd, a, TILE_RESIZE_WORDS, &out[2])) {
      out[0].stage = out[2].stage;
      hr = out[2].hr;
      goto done;
   }
   out[3].stage = "read B after regrow";
   if (!tile_read_words(d, rd, b, TILE_RESIZE_WORDS, &out[3])) {
      out[0].stage = out[3].stage;
      hr = out[3].hr;
      goto done;
   }
   out[4].stage = "read C after regrow";
   if (!tile_read_words(d, rd, c, TILE_RESIZE_WORDS, &out[4])) {
      out[0].stage = out[4].stage;
      hr = out[4].hr;
      goto done;
   }
   ok = 1;

done:
   if (!ok) {
      out[0].stage = out[0].stage ? out[0].stage : stage;
      out[0].hr = hr;
      for (int i = 0; i < 5; i++) {
         free(out[i].data);
         out[i].data = NULL;
      }
   }
   free(src);
   if (c) {
      c->lpVtbl->Release(c);
   }
   if (b) {
      b->lpVtbl->Release(b);
   }
   if (a) {
      a->lpVtbl->Release(a);
   }
   if (pool) {
      pool->lpVtbl->Release(pool);
   }
   return ok;
}

/* 期望值的五段：A、B（缩小后）、A、B、C（再增长后）；B 两次都应是同一图样。 */
static void
tile_resize_expected(uint32_t *out[5])
{
   tile_fill_words_salt(out[0], TILE_RESIZE_WORDS, 0x11111111u);
   tile_fill_words_salt(out[1], TILE_RESIZE_WORDS, 0x22222222u);
   tile_fill_words_salt(out[2], TILE_RESIZE_WORDS, 0x11111111u);
   tile_fill_words_salt(out[3], TILE_RESIZE_WORDS, 0x22222222u);
   tile_fill_words_salt(out[4], TILE_RESIZE_WORDS, 0x33333333u);
}

static void
t_tile_resize(pdev_t *dut, pdev_t *ref)
{
   tile_dev_t td, tr;
   ID3DBlob *rd = NULL;
   tile_res_t da[5], ra[5];
   uint32_t *exp[5];
   cmp_t r;
   char det[320] = "";
   static const char *const seg[5] = { "A after shrink", "B after shrink", "A after regrow", "B after regrow",
                                       "C after regrow" };
   int ok = 1, ref_ok = 0, ds = 0, rs = 0;

   for (int i = 0; i < 5; i++) {
      memset(&da[i], 0, sizeof(da[i]));
      memset(&ra[i], 0, sizeof(ra[i]));
      exp[i] = NULL;
   }
   if (!tile_gate("tile_resize", dut, ref, &td, &tr, &ref_ok, det, sizeof(det))) {
      goto done;
   }
   g_step = "tile_resize compile";
   rd = compile_hlsl(TILE_HLSL_BUF_READ, "tile_buf_read", "cs_5_0");
   if (!rd) {
      test_skip("tile_resize", "no D3DCompile / shader compile failed, see line above");
      goto done;
   }
   for (int i = 0; i < 5; i++) {
      exp[i] = malloc(TILE_RESIZE_WORDS * sizeof(uint32_t));
      if (!exp[i]) {
         test_fail("tile_resize", "malloc failed");
         goto done;
      }
   }
   tile_resize_expected(exp);

   g_step = "tile_resize dut";
   ds = tile_resize_side(dut, &td, rd, da);
   if (ref_ok) {
      g_step = "tile_resize ref";
      rs = tile_resize_side(ref, &tr, rd, ra);
      if (!rs) {
         printf("    NOTE: tile_resize ref not run: %s failed hr=0x%08lx\n", ra[0].stage, (unsigned long)ra[0].hr);
         fflush(stdout);
      }
   }
   if (!ds) {
      snprintf(det, sizeof(det), "dut %s failed hr=0x%08lx", da[0].stage, (unsigned long)da[0].hr);
      test_fail("tile_resize", det);
      goto done;
   }

   for (int i = 0; i < 5 && ok; i++) {
      cmp_bytes(da[i].data, exp[i], TILE_RESIZE_WORDS * sizeof(uint32_t), &r);
      if (!r.ok) {
         snprintf(det, sizeof(det), "%s vs expected word %zu: got 0x%08x want 0x%08x", seg[i], r.pos / 4u, r.got,
                  r.want);
         ok = 0;
      }
   }
   if (ok && rs) {
      for (int i = 0; i < 5 && ok; i++) {
         cmp_bytes(da[i].data, ra[i].data, TILE_RESIZE_WORDS * sizeof(uint32_t), &r);
         if (!r.ok) {
            snprintf(det, sizeof(det), "%s vs ref word %zu: got 0x%08x want 0x%08x", seg[i], r.pos / 4u, r.got, r.want);
            ok = 0;
         }
      }
   }
   if (ok) {
      if (rs) {
         test_pass("tile_resize", "grow, map new tiles, shrink (old mappings still readable), grow again, "
                                  "5 x 131072 bytes identical");
      } else {
         tile_ref_only_reason(&tr, &ra[0], det, sizeof(det));
         test_pass("tile_resize", det);
      }
   } else {
      test_fail("tile_resize", det);
   }
done:
   for (int i = 0; i < 5; i++) {
      free(da[i].data);
      free(ra[i].data);
      free(exp[i]);
   }
   if (rd) {
      rd->lpVtbl->Release(rd);
   }
   tile_release(&tr);
   tile_release(&td);
}

/* ---- tile_mips ------------------------------------------------------------------------------------- */

typedef struct {
   HRESULT hr;
   const char *stage;
   UINT ntiles, packed_mips, packed_tiles, packed_start, standard_mips;
   UINT width[TILE_TEX_MIPS], height[TILE_TEX_MIPS];
   uint32_t *pix[TILE_TEX_MIPS];
   UINT words[TILE_TEX_MIPS];
} tile_mips_res;

/* 512×512、10 级 mip 的平铺纹理：先查总块数与打包信息，全部块映射到池，写满 mip 0，GenerateMips
 * 生成其余各级，再逐级经 SRV 读回。带打包 mip 时整段用 bUseBox=FALSE 映射（规格 5.9.3.1）。 */
static int
tile_mips_side(pdev_t *d, tile_dev_t *t, ID3DBlob *rd, tile_mips_res *r)
{
   ID3D11Texture2D *tex = NULL;
   ID3D11Buffer *pool = NULL;
   ID3D11ShaderResourceView *srv_all = NULL;
   uint8_t *src = NULL;
   D3D11_TILE_SHAPE shape;
   D3D11_PACKED_MIP_DESC packed;
   HRESULT hr = S_OK;
   const char *stage = "CreateTexture2D(tiled 512x512 10 mips)";
   int ok = 0;

   memset(r, 0, sizeof(*r));
   r->stage = stage;
   tex = tile_mk_tiled_tex_ex(d, TILE_TEX_W, TILE_TEX_H, TILE_TEX_MIPS, DXGI_FORMAT_R8G8B8A8_UNORM,
                              D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET,
                              D3D11_RESOURCE_MISC_TILED | D3D11_RESOURCE_MISC_GENERATE_MIPS, 1u, &hr);
   if (!tex) {
      goto done;
   }
   r->stage = "GetResourceTiling";
   memset(&shape, 0, sizeof(shape));
   memset(&packed, 0, sizeof(packed));
   r->ntiles = 0;
   t->dev2->lpVtbl->GetResourceTiling(t->dev2, (ID3D11Resource *)tex, &r->ntiles, &packed, &shape, NULL, 0, NULL);
   if (r->ntiles == 0) {
      hr = E_FAIL;
      goto done;
   }
   if (shape.WidthInTexels != TILE_TEX_TW || shape.HeightInTexels != TILE_TEX_TH || shape.DepthInTexels != 1u) {
      printf("    tile_mips block shape=%ux%ux%u, want %ux%ux1\n", shape.WidthInTexels, shape.HeightInTexels,
             shape.DepthInTexels, TILE_TEX_TW, TILE_TEX_TH);
      fflush(stdout);
      hr = E_INVALIDARG;
      goto done;
   }
   r->packed_mips = packed.NumPackedMips;
   r->packed_tiles = packed.NumTilesForPackedMips;
   r->packed_start = packed.StartTileIndexInOverallResource;
   r->standard_mips = packed.NumStandardMips;

   r->stage = "CreateBuffer(tile pool)";
   pool = tile_mk_pool(d, (UINT64)r->ntiles * TILE_BYTES, &hr);
   if (!pool) {
      goto done;
   }
   r->stage = "UpdateTileMappings(all tiles)";
   hr = tile_map_run(t, (ID3D11Resource *)tex, r->ntiles, pool, 0u);
   if (FAILED(hr)) {
      goto done;
   }

   r->stage = "UpdateTiles(mip 0)";
   src = malloc(16u * TILE_BYTES);
   if (!src) {
      hr = E_OUTOFMEMORY;
      goto done;
   }
   tile_fill_tex(src, 16u);
   tile_update_run_at(t, (ID3D11Resource *)tex, 0u, 16u, src);

   r->stage = "CreateShaderResourceView(all mips)";
   srv_all = tile_mk_srv_mip(d, tex, DXGI_FORMAT_R8G8B8A8_UNORM, 0u, TILE_TEX_MIPS, &hr);
   if (!srv_all) {
      goto done;
   }
   r->stage = "GenerateMips";
   d->ctx->lpVtbl->GenerateMips(d->ctx, srv_all);

   for (UINT m = 0; m < TILE_TEX_MIPS; m++) {
      r->width[m] = TILE_TEX_W >> m;
      r->height[m] = TILE_TEX_H >> m;
      if (r->width[m] == 0) {
         r->width[m] = 1;
      }
      if (r->height[m] == 0) {
         r->height[m] = 1;
      }
      r->stage = (m == 0) ? "read mip 0" : "read mip";
      if (!tile_cs_tex_read(d, rd, tex, DXGI_FORMAT_R8G8B8A8_UNORM, m, r->width[m], r->height[m], 16u, &r->pix[m],
                            &r->words[m], &hr, &stage)) {
         r->stage = stage;
         goto done;
      }
   }
   ok = 1;

done:
   if (!ok) {
      r->hr = hr;
      for (UINT m = 0; m < TILE_TEX_MIPS; m++) {
         free(r->pix[m]);
         r->pix[m] = NULL;
      }
   }
   free(src);
   if (srv_all) {
      srv_all->lpVtbl->Release(srv_all);
   }
   if (pool) {
      pool->lpVtbl->Release(pool);
   }
   if (tex) {
      tex->lpVtbl->Release(tex);
   }
   return ok;
}

/* mip 0 的 CPU 期望图：512×512 按 4×4 个 128×128 的块排，每块的图样与 tile_fill_tex 写入的一致。 */
static void
tile_mip0_expected(uint32_t *out)
{
   for (unsigned y = 0; y < TILE_TEX_H; y++) {
      for (unsigned x = 0; x < TILE_TEX_W; x++) {
         uint8_t px[4];
         const unsigned t = (y / TILE_TEX_TH) * 4u + (x / TILE_TEX_TW);
         tile_tex_pixel(px, t, x % TILE_TEX_TW, y % TILE_TEX_TH);
         const size_t o = ((size_t)y * TILE_TEX_W + x) * 4u;
         for (unsigned c = 0; c < 4u; c++) {
            out[o + c] = px[c];
         }
      }
   }
}

static void
t_tile_mips(pdev_t *dut, pdev_t *ref)
{
   tile_dev_t td, tr;
   ID3DBlob *rd = NULL;
   tile_mips_res da, ra;
   uint32_t *exp = NULL;
   cmp_t r;
   char det[320] = "";
   int ok = 1, ref_ok = 0, ds = 0, rs = 0;

   memset(&da, 0, sizeof(da));
   memset(&ra, 0, sizeof(ra));
   if (!tile_gate("tile_mips", dut, ref, &td, &tr, &ref_ok, det, sizeof(det))) {
      goto done;
   }
   g_step = "tile_mips compile";
   rd = compile_hlsl(TILE_HLSL_TEX_UNORM_READ, "tile_tex_unorm_read", "cs_5_0");
   if (!rd) {
      test_skip("tile_mips", "no D3DCompile / shader compile failed, see line above");
      goto done;
   }
   exp = malloc(TILE_TEX_W * TILE_TEX_H * 4u * sizeof(uint32_t));
   if (!exp) {
      test_fail("tile_mips", "malloc failed");
      goto done;
   }
   tile_mip0_expected(exp);

   g_step = "tile_mips dut";
   ds = tile_mips_side(dut, &td, rd, &da);
   if (ref_ok) {
      g_step = "tile_mips ref";
      rs = tile_mips_side(ref, &tr, rd, &ra);
      if (!rs) {
         printf("    NOTE: tile_mips ref not run: %s failed hr=0x%08lx\n", ra.stage, (unsigned long)ra.hr);
         fflush(stdout);
      }
   }
   if (!ds) {
      snprintf(det, sizeof(det), "dut %s failed hr=0x%08lx", da.stage, (unsigned long)da.hr);
      test_fail("tile_mips", det);
      goto done;
   }
   printf("    NOTE: tile_mips dut tiles=%u packed_mips=%u packed_tiles=%u packed_start=%u standard_mips=%u\n",
          da.ntiles, da.packed_mips, da.packed_tiles, da.packed_start, da.standard_mips);
   if (ref_ok) {
      printf("    NOTE: tile_mips ref tiles=%u packed_mips=%u packed_tiles=%u packed_start=%u standard_mips=%u\n",
             ra.ntiles, ra.packed_mips, ra.packed_tiles, ra.packed_start, ra.standard_mips);
   }
   fflush(stdout);

   cmp_bytes(da.pix[0], exp, (size_t)TILE_TEX_W * TILE_TEX_H * 4u * sizeof(uint32_t), &r);
   if (!r.ok) {
      snprintf(det, sizeof(det), "dut mip 0 vs expected word %zu: got 0x%08x want 0x%08x", r.pos / 4u, r.got, r.want);
      ok = 0;
   }
   if (ok && rs) {
      cmp_bytes(ra.pix[0], exp, (size_t)TILE_TEX_W * TILE_TEX_H * 4u * sizeof(uint32_t), &r);
      if (!r.ok) {
         snprintf(det, sizeof(det), "ref mip 0 vs expected word %zu: got 0x%08x want 0x%08x", r.pos / 4u, r.got, r.want);
         ok = 0;
      }
   }
   if (ok && rs) {
      for (UINT m = 0; m < TILE_TEX_MIPS && ok; m++) {
         cmp_bytes_tol(da.pix[m], ra.pix[m], (size_t)da.words[m] * sizeof(uint32_t), 1, &r);
         if (!r.ok) {
            snprintf(det, sizeof(det), "mip %u dut vs ref word %zu: got 0x%08x want 0x%08x (tol 1)", m, r.pos / 4u,
                     r.got, r.want);
            ok = 0;
         }
      }
   }
   if (ok) {
      if (rs) {
         test_pass("tile_mips", "10 mips all mapped, GenerateMips, every mip within 1 per byte of WARP");
      } else {
         printf("    NOTE: tile_mips ref tiling unavailable, only mip 0 has a CPU image; mips 1..9 not compared\n");
         fflush(stdout);
         test_skip("tile_mips", "ref tiling unavailable, generated mips have no reference");
      }
   } else {
      test_fail("tile_mips", det);
   }
done:
   for (UINT m = 0; m < TILE_TEX_MIPS; m++) {
      free(da.pix[m]);
      free(ra.pix[m]);
   }
   free(exp);
   if (rd) {
      rd->lpVtbl->Release(rd);
   }
   tile_release(&tr);
   tile_release(&td);
}

/* ---- tile_msaa4x ------------------------------------------------------------------------------------ */

/* 4 个采样的平铺渲染目标：映射全部块，清成黑后画右半幅三角形，解析到单采样普通目标再读回。
 * 解析结果只与块的物理位置和采样数有关，与块形状无关，因此用 CPU 期望图与 WARP 各判一遍。 */
static int
tile_msaa4x_side(pdev_t *d, tile_dev_t *t, ID3DBlob *vs, ID3DBlob *ps, rb_t *out, HRESULT *hr, const char **stage)
{
   ID3D11Texture2D *tex = NULL, *dst = NULL;
   ID3D11Buffer *pool = NULL;
   ID3D11RenderTargetView *rtv = NULL;
   UINT ntiles = 0;
   D3D11_TILE_SHAPE shape;
   int ok = 0;

   memset(out, 0, sizeof(*out));
   *stage = "CreateTexture2D(tiled 4x MSAA)";
   tex = tile_mk_tiled_tex_ex(d, TILE_R32_W, TILE_R32_H, 1u, DXGI_FORMAT_R8G8B8A8_UNORM,
                              D3D11_BIND_RENDER_TARGET, D3D11_RESOURCE_MISC_TILED, 4u, hr);
   if (!tex) {
      goto done;
   }
   *stage = "GetResourceTiling";
   if (!tile_query_shape(t, (ID3D11Resource *)tex, &ntiles, &shape) || ntiles == 0) {
      *hr = E_FAIL;
      goto done;
   }
   *stage = "CreateBuffer(tile pool)";
   pool = tile_mk_pool(d, (UINT64)ntiles * TILE_BYTES, hr);
   if (!pool) {
      goto done;
   }
   *stage = "UpdateTileMappings(all tiles)";
   *hr = tile_map_run(t, (ID3D11Resource *)tex, ntiles, pool, 0u);
   if (FAILED(*hr)) {
      goto done;
   }
   *stage = "CreateRenderTargetView";
   rtv = tile_mk_rtv(d, tex, hr);
   if (!rtv) {
      goto done;
   }
   const float bg[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
   d->ctx->lpVtbl->ClearRenderTargetView(d->ctx, rtv, bg);
   *stage = "draw";
   if (!tile_draw3(d, rtv, TILE_R32_W, TILE_R32_H, vs, ps, hr, stage)) {
      goto done;
   }
   *stage = "CreateTexture2D(resolve destination)";
   dst = tile_mk_plain_tex(d, TILE_R32_W, TILE_R32_H, DXGI_FORMAT_R8G8B8A8_UNORM, hr);
   if (!dst) {
      goto done;
   }
   *stage = "ResolveSubresource";
   d->ctx->lpVtbl->ResolveSubresource(d->ctx, (ID3D11Resource *)dst, 0, (ID3D11Resource *)tex, 0,
                                      DXGI_FORMAT_R8G8B8A8_UNORM);
   *stage = "readback";
   if (!readback_tex2d(d->dev, d->ctx, dst, out, hr)) {
      goto done;
   }
   ok = 1;

done:
   if (rtv) {
      rtv->lpVtbl->Release(rtv);
   }
   if (dst) {
      dst->lpVtbl->Release(dst);
   }
   if (pool) {
      pool->lpVtbl->Release(pool);
   }
   if (tex) {
      tex->lpVtbl->Release(tex);
   }
   return ok;
}

/* 期望图：左 64 列是清屏黑，右 64 列是像素着色器的 (0.25, 0.5, 0.75, 1)。 */
static void
tile_msaa_expected(uint8_t *out)
{
   for (unsigned y = 0; y < TILE_R32_H; y++) {
      for (unsigned x = 0; x < TILE_R32_W; x++) {
         uint8_t *px = out + ((size_t)y * TILE_R32_W + x) * 4u;
         if (x < TILE_R32_W / 2u) {
            px[0] = 0x00;
            px[1] = 0x00;
            px[2] = 0x00;
            px[3] = 0xFF;
         } else {
            px[0] = 0x40;
            px[1] = 0x80;
            px[2] = 0xBF;
            px[3] = 0xFF;
         }
      }
   }
}

static void
t_tile_msaa4x(pdev_t *dut, pdev_t *ref)
{
   tile_dev_t td, tr;
   ID3DBlob *vs = NULL, *ps = NULL;
   rb_t da, ra;
   uint8_t *exp = NULL;
   cmp_t r;
   char det[320] = "";
   int ok = 1, ref_ok = 0, ds = 0, rs = 0;
   HRESULT dhr = S_OK, rhr = S_OK;
   const char *dstage = "?", *rstage = "?";

   memset(&da, 0, sizeof(da));
   memset(&ra, 0, sizeof(ra));
   if (!tile_gate("tile_msaa4x", dut, ref, &td, &tr, &ref_ok, det, sizeof(det))) {
      goto done;
   }
   g_step = "tile_msaa4x compile";
   vs = compile_hlsl(TILE_HLSL_VS_RIGHT, "tile_vs_right", "vs_5_0");
   ps = compile_hlsl(TILE_HLSL_PS_COLOR, "tile_ps_color", "ps_5_0");
   if (!vs || !ps) {
      test_skip("tile_msaa4x", "no D3DCompile / shader compile failed, see line above");
      goto done;
   }
   exp = malloc((size_t)TILE_R32_W * TILE_R32_H * 4u);
   if (!exp) {
      test_fail("tile_msaa4x", "malloc failed");
      goto done;
   }
   tile_msaa_expected(exp);

   g_step = "tile_msaa4x dut";
   ds = tile_msaa4x_side(dut, &td, vs, ps, &da, &dhr, &dstage);
   if (ref_ok) {
      g_step = "tile_msaa4x ref";
      rs = tile_msaa4x_side(ref, &tr, vs, ps, &ra, &rhr, &rstage);
      if (!rs) {
         printf("    NOTE: tile_msaa4x ref not run: %s failed hr=0x%08lx\n", rstage, (unsigned long)rhr);
         fflush(stdout);
      }
   }
   if (!ds) {
      snprintf(det, sizeof(det), "dut %s failed hr=0x%08lx", dstage, (unsigned long)dhr);
      test_fail("tile_msaa4x", det);
      goto done;
   }

   cmp_tex_rows(da.data, da.row_pitch, exp, (SIZE_T)TILE_R32_W * 4u, TILE_R32_W, TILE_R32_H, 1, &r);
   if (!r.ok) {
      snprintf(det, sizeof(det), "dut vs expected pixel %zu: got 0x%02x want 0x%02x (tol 1)", r.pos / 4u, r.got, r.want);
      ok = 0;
   }
   if (ok && rs) {
      cmp_tex_rows(da.data, da.row_pitch, ra.data, ra.row_pitch, TILE_R32_W, TILE_R32_H, 1, &r);
      if (!r.ok) {
         snprintf(det, sizeof(det), "dut vs ref pixel %zu: got 0x%02x want 0x%02x (tol 1)", r.pos / 4u, r.got, r.want);
         ok = 0;
      }
   }
   if (ok) {
      if (rs) {
         test_pass("tile_msaa4x", "4x MSAA tiled render target resolved to single sample, 128x128 within 1 per byte");
      } else {
         snprintf(det, sizeof(det), "dut only; ref %s failed hr=0x%08lx", rstage, (unsigned long)rhr);
         test_pass("tile_msaa4x", det);
      }
   } else {
      test_fail("tile_msaa4x", det);
   }
done:
   free(da.data);
   free(ra.data);
   free(exp);
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   tile_release(&tr);
   tile_release(&td);
}

/* ---- tile_rt_uav ----------------------------------------------------------------------------------- */

/* 平铺 R32_UINT 渲染目标：先整幅画颜色 A，再改映射到池里的另一块（块内容由一份辅助平铺纹理先写满
 * 图样），画右半幅颜色 B，最后用 UAV 写左上一块；读回整张。改映射必须等第一遍画完，否则第一遍会落到
 * 新映射上，读回的左半幅就不是图样。 */
static int
tile_rt_uav_side(pdev_t *d, tile_dev_t *t, ID3DBlob *vs_full, ID3DBlob *vs_right, ID3DBlob *ps_a, ID3DBlob *ps_b,
                 ID3DBlob *patch, ID3DBlob *rd, uint32_t **out, UINT *out_words, HRESULT *hr, const char **stage)
{
   ID3D11Texture2D *init = NULL, *rt = NULL;
   ID3D11Buffer *pool = NULL;
   ID3D11RenderTargetView *rtv = NULL;
   ID3D11UnorderedAccessView *uav = NULL;
   uint32_t *src = NULL;
   static const uint32_t salt = 0x0F0F0F0Fu;
   int ok = 0;

   *out = NULL;
   *out_words = 0;
   *stage = "CreateTexture2D(tiled init)";
   init = tile_mk_tiled_tex_ex(d, TILE_R32_W, TILE_R32_H, 1u, DXGI_FORMAT_R32_UINT, D3D11_BIND_SHADER_RESOURCE,
                               D3D11_RESOURCE_MISC_TILED, 1u, hr);
   if (!init) {
      goto done;
   }
   *stage = "CreateTexture2D(tiled render target)";
   rt = tile_mk_tiled_tex_ex(d, TILE_R32_W, TILE_R32_H, 1u, DXGI_FORMAT_R32_UINT,
                             D3D11_BIND_RENDER_TARGET | D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE,
                             D3D11_RESOURCE_MISC_TILED, 1u, hr);
   if (!rt) {
      goto done;
   }
   *stage = "GetResourceTiling";
   {
      UINT ntiles = 0;
      D3D11_TILE_SHAPE shape;
      if (!tile_query_shape(t, (ID3D11Resource *)rt, &ntiles, &shape) || ntiles != 1u) {
         *hr = E_FAIL;
         goto done;
      }
      if (shape.WidthInTexels != TILE_R32_W || shape.HeightInTexels != TILE_R32_H || shape.DepthInTexels != 1u) {
         *hr = E_INVALIDARG;
         goto done;
      }
   }
   *stage = "CreateBuffer(tile pool)";
   pool = tile_mk_pool(d, 2u * (UINT64)TILE_BYTES, hr);
   if (!pool) {
      goto done;
   }
   *stage = "UpdateTileMappings(init -> pool 1)";
   *hr = tile_map_run(t, (ID3D11Resource *)init, 1u, pool, 1u);
   if (FAILED(*hr)) {
      goto done;
   }
   *stage = "UpdateTileMappings(rt -> pool 0)";
   *hr = tile_map_run(t, (ID3D11Resource *)rt, 1u, pool, 0u);
   if (FAILED(*hr)) {
      goto done;
   }
   *stage = "UpdateTiles(init)";
   src = malloc(TILE_BYTES);
   if (!src) {
      *hr = E_OUTOFMEMORY;
      goto done;
   }
   for (UINT i = 0; i < TILE_R32_WORDS; i++) {
      src[i] = tile_word(i) + salt;
   }
   tile_update_run_at(t, (ID3D11Resource *)init, 0u, 1u, src);

   *stage = "CreateRenderTargetView";
   rtv = tile_mk_rtv(d, rt, hr);
   if (!rtv) {
      goto done;
   }
   *stage = "draw full-screen color A";
   if (!tile_draw3(d, rtv, TILE_R32_W, TILE_R32_H, vs_full, ps_a, hr, stage)) {
      goto done;
   }
   *stage = "UpdateTileMappings(rt -> pool 1)";
   *hr = tile_map_one(t, (ID3D11Resource *)rt, 0u, pool, 1u);
   if (FAILED(*hr)) {
      goto done;
   }
   *stage = "TiledResourceBarrier(init, rt)";
   t->ctx2->lpVtbl->TiledResourceBarrier(t->ctx2, (ID3D11DeviceChild *)init, (ID3D11DeviceChild *)rt);
   *stage = "draw right half colour B";
   if (!tile_draw3(d, rtv, TILE_R32_W, TILE_R32_H, vs_right, ps_b, hr, stage)) {
      goto done;
   }

   *stage = "CreateUnorderedAccessView(rt)";
   uav = tile_mk_uav_tex(d, rt, DXGI_FORMAT_R32_UINT, hr);
   if (!uav) {
      goto done;
   }
   *stage = "UAV patch dispatch";
   {
      ID3D11ComputeShader *cs = mk_cs(d, patch, hr);
      if (!cs) {
         goto done;
      }
      d->ctx->lpVtbl->CSSetUnorderedAccessViews(d->ctx, 0, 1, &uav, NULL);
      d->ctx->lpVtbl->CSSetShader(d->ctx, cs, NULL, 0);
      d->ctx->lpVtbl->Dispatch(d->ctx, 1, 1, 1);
      cs_unbind_all(d);
      cs->lpVtbl->Release(cs);
   }
   *stage = "SRV read of rt";
   if (!tile_cs_tex_read(d, rd, rt, DXGI_FORMAT_R32_UINT, 0u, TILE_R32_W, TILE_R32_H, 4u, out, out_words, hr,
                         stage)) {
      goto done;
   }
   ok = 1;

done:
   free(src);
   if (uav) {
      uav->lpVtbl->Release(uav);
   }
   if (rtv) {
      rtv->lpVtbl->Release(rtv);
   }
   if (pool) {
      pool->lpVtbl->Release(pool);
   }
   if (rt)
      rt->lpVtbl->Release(rt);
   if (init) {
      init->lpVtbl->Release(init);
   }
   return ok;
}

/* 期望图按调用次序算出：左上 16×16 是 UAV 的 0xAABBCCDD，右半幅是第二遍的 0x11223344，其余是辅助
 * 纹理写入的图样。第一遍整幅画的 0x55667788 不应出现在任何像素上。 */
static void
tile_rt_uav_expected(uint32_t *out)
{
   for (unsigned y = 0; y < TILE_R32_H; y++) {
      for (unsigned x = 0; x < TILE_R32_W; x++) {
         uint32_t v;
         if (x < 16u && y < 16u) {
            v = 0xAABBCCDDu;
         } else if (x >= TILE_R32_W / 2u) {
            v = 0x11223344u;
         } else {
            v = tile_word(y * TILE_R32_W + x) + 0x0F0F0F0Fu;
         }
         out[y * TILE_R32_W + x] = v;
      }
   }
}

static void
t_tile_rt_uav(pdev_t *dut, pdev_t *ref)
{
   tile_dev_t td, tr;
   ID3DBlob *vs_full = NULL, *vs_right = NULL, *ps_a = NULL, *ps_b = NULL, *patch = NULL, *rd = NULL;
   uint32_t *dw = NULL, *rw = NULL, *exp = NULL;
   UINT dn = 0, rn = 0;
   cmp_t r;
   char det[320] = "";
   int ok = 1, ref_ok = 0, ds = 0, rs = 0;
   HRESULT dhr = S_OK, rhr = S_OK;
   const char *dstage = "?", *rstage = "?";

   if (!tile_gate("tile_rt_uav", dut, ref, &td, &tr, &ref_ok, det, sizeof(det))) {
      goto done;
   }
   g_step = "tile_rt_uav compile";
   vs_full = compile_hlsl(HLSL_VS_FULL, "vs_full", "vs_5_0");
   vs_right = compile_hlsl(TILE_HLSL_VS_RIGHT, "tile_vs_right", "vs_5_0");
   ps_a = compile_hlsl(TILE_HLSL_PS_U32_A, "tile_ps_u32_a", "ps_5_0");
   ps_b = compile_hlsl(TILE_HLSL_PS_U32_B, "tile_ps_u32_b", "ps_5_0");
   patch = compile_hlsl(TILE_HLSL_UAV_PATCH, "tile_uav_patch", "cs_5_0");
   rd = compile_hlsl(TILE_HLSL_TEX_U32_READ, "tile_tex_u32_read", "cs_5_0");
   if (!vs_full || !vs_right || !ps_a || !ps_b || !patch || !rd) {
      test_skip("tile_rt_uav", "no D3DCompile / shader compile failed, see line above");
      goto done;
   }
   exp = malloc(TILE_R32_WORDS * sizeof(uint32_t));
   if (!exp) {
      test_fail("tile_rt_uav", "malloc failed");
      goto done;
   }
   tile_rt_uav_expected(exp);

   g_step = "tile_rt_uav dut";
   ds = tile_rt_uav_side(dut, &td, vs_full, vs_right, ps_a, ps_b, patch, rd, &dw, &dn, &dhr, &dstage);
   if (ref_ok) {
      g_step = "tile_rt_uav ref";
      rs = tile_rt_uav_side(ref, &tr, vs_full, vs_right, ps_a, ps_b, patch, rd, &rw, &rn, &rhr, &rstage);
      if (!rs) {
         printf("    NOTE: tile_rt_uav ref not run: %s failed hr=0x%08lx\n", rstage, (unsigned long)rhr);
         fflush(stdout);
      }
   }
   if (!ds) {
      snprintf(det, sizeof(det), "dut %s failed hr=0x%08lx", dstage, (unsigned long)dhr);
      test_fail("tile_rt_uav", det);
      goto done;
   }

   cmp_bytes(dw, exp, TILE_R32_WORDS * sizeof(uint32_t), &r);
   if (!r.ok) {
      snprintf(det, sizeof(det), "dut vs expected pixel (%u,%u): got 0x%08x want 0x%08x", (unsigned)((r.pos / 4u) %
                     TILE_R32_W), (unsigned)((r.pos / 4u) / TILE_R32_W), r.got, r.want);
      ok = 0;
   }
   if (ok && rs) {
      cmp_bytes(dw, rw, TILE_R32_WORDS * sizeof(uint32_t), &r);
      if (!r.ok) {
         snprintf(det, sizeof(det), "dut vs ref pixel (%u,%u): got 0x%08x want 0x%08x",
                  (unsigned)((r.pos / 4u) % TILE_R32_W), (unsigned)((r.pos / 4u) / TILE_R32_W), r.got, r.want);
         ok = 0;
      }
   }
   if (ok) {
      if (rs) {
         test_pass("tile_rt_uav", "draw, remap, draw, UAV patch on the same tiled texture, 128x128 identical");
      } else {
         snprintf(det, sizeof(det), "dut only; ref %s failed hr=0x%08lx", rstage, (unsigned long)rhr);
         test_pass("tile_rt_uav", det);
      }
   } else {
      test_fail("tile_rt_uav", det);
   }
done:
   free(dw);
   free(rw);
   free(exp);
   if (rd) {
      rd->lpVtbl->Release(rd);
   }
   if (patch) {
      patch->lpVtbl->Release(patch);
   }
   if (ps_b) {
      ps_b->lpVtbl->Release(ps_b);
   }
   if (ps_a) {
      ps_a->lpVtbl->Release(ps_a);
   }
   if (vs_right) {
      vs_right->lpVtbl->Release(vs_right);
   }
   if (vs_full) {
      vs_full->lpVtbl->Release(vs_full);
   }
   tile_release(&tr);
   tile_release(&td);
}

/* ---- tile_barrier ---------------------------------------------------------------------------------- */

/* A、B 两份平铺缓冲都映到同一组池块：经 UAV 写 A，调用 TiledResourceBarrier(A, B)，再经 SRV 读 B 与 A。
 * 驱动不知道两份资源共享池内存，屏障必须把 A 的写与 B 的读排成次序（规格 5.9.3.5）。 */
static int
tile_barrier_side(pdev_t *d, tile_dev_t *t, ID3DBlob *wr, ID3DBlob *rd, tile_res_t *a_out, tile_res_t *b_out)
{
   ID3D11Buffer *a = NULL, *b = NULL, *pool = NULL;
   ID3D11UnorderedAccessView *uav = NULL;
   HRESULT hr = S_OK;
   const char *stage = "CreateBuffer(tiled A)";
   int ok = 0;

   memset(a_out, 0, sizeof(*a_out));
   memset(b_out, 0, sizeof(*b_out));
   a_out->stage = stage;
   b_out->stage = stage;
   a = tile_mk_tiled_buf(d, TILE_BUF_WORDS * 4u, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS, &hr);
   if (!a) {
      goto done;
   }
   a_out->stage = "CreateBuffer(tiled B)";
   b_out->stage = a_out->stage;
   b = tile_mk_tiled_buf(d, TILE_BUF_WORDS * 4u, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS, &hr);
   if (!b) {
      goto done;
   }
   a_out->stage = "CreateBuffer(tile pool)";
   b_out->stage = a_out->stage;
   pool = tile_mk_pool(d, TILE_RES_TILES * (UINT64)TILE_BYTES, &hr);
   if (!pool) {
      goto done;
   }
   a_out->stage = "UpdateTileMappings(A)";
   b_out->stage = a_out->stage;
   hr = tile_map_run(t, (ID3D11Resource *)a, TILE_RES_TILES, pool, 0u);
   if (FAILED(hr)) {
      goto done;
   }
   a_out->stage = "UpdateTileMappings(B)";
   b_out->stage = a_out->stage;
   hr = tile_map_run(t, (ID3D11Resource *)b, TILE_RES_TILES, pool, 0u);
   if (FAILED(hr)) {
      goto done;
   }
   a_out->stage = "UAV write dispatch";
   b_out->stage = a_out->stage;
   uav = tile_mk_uav_u32(d, a, TILE_BUF_WORDS, &hr);
   if (!uav) {
      goto done;
   }
   {
      const char *sub = "?";
      if (!tile_run_buf_write(d, wr, uav, TILE_BUF_WORDS, &hr, &sub)) {
         a_out->stage = sub;
         b_out->stage = sub;
         goto done;
      }
   }
   a_out->stage = "TiledResourceBarrier(A, B)";
   b_out->stage = a_out->stage;
   t->ctx2->lpVtbl->TiledResourceBarrier(t->ctx2, (ID3D11DeviceChild *)a, (ID3D11DeviceChild *)b);
   a_out->stage = "SRV read of B";
   b_out->stage = a_out->stage;
   if (!tile_read_words(d, rd, b, TILE_BUF_WORDS, b_out)) {
      a_out->stage = b_out->stage;
      hr = b_out->hr;
      goto done;
   }
   a_out->stage = "SRV read of A";
   if (!tile_read_words(d, rd, a, TILE_BUF_WORDS, a_out)) {
      hr = a_out->hr;
      goto done;
   }
   ok = 1;

done:
   if (!ok) {
      a_out->hr = hr;
      b_out->hr = hr;
      free(a_out->data);
      a_out->data = NULL;
      free(b_out->data);
      b_out->data = NULL;
   }
   if (uav) {
      uav->lpVtbl->Release(uav);
   }
   if (pool) {
      pool->lpVtbl->Release(pool);
   }
   if (b) {
      b->lpVtbl->Release(b);
   }
   if (a) {
      a->lpVtbl->Release(a);
   }
   return ok;
}

static void
t_tile_barrier(pdev_t *dut, pdev_t *ref)
{
   tile_dev_t td, tr;
   ID3DBlob *wr = NULL, *rd = NULL;
   tile_res_t da, db, ra, rb_res;
   uint32_t *exp = NULL;
   cmp_t r;
   char det[320] = "";
   int ok = 1, ref_ok = 0, ds = 0, rs = 0;

   memset(&da, 0, sizeof(da));
   memset(&db, 0, sizeof(db));
   memset(&ra, 0, sizeof(ra));
   memset(&rb_res, 0, sizeof(rb_res));
   if (!tile_gate("tile_barrier", dut, ref, &td, &tr, &ref_ok, det, sizeof(det))) {
      goto done;
   }
   g_step = "tile_barrier compile";
   wr = compile_hlsl(TILE_HLSL_BUF_WRITE, "tile_buf_write", "cs_5_0");
   rd = compile_hlsl(TILE_HLSL_BUF_READ, "tile_buf_read", "cs_5_0");
   if (!wr || !rd) {
      test_skip("tile_barrier", "no D3DCompile / shader compile failed, see line above");
      goto done;
   }
   exp = malloc(TILE_BUF_WORDS * sizeof(uint32_t));
   if (!exp) {
      test_fail("tile_barrier", "malloc failed");
      goto done;
   }
   tile_fill_words(exp, TILE_BUF_WORDS);

   g_step = "tile_barrier dut";
   ds = tile_barrier_side(dut, &td, wr, rd, &da, &db);
   if (ref_ok) {
      g_step = "tile_barrier ref";
      rs = tile_barrier_side(ref, &tr, wr, rd, &ra, &rb_res);
      if (!rs) {
         printf("    NOTE: tile_barrier ref not run: %s failed hr=0x%08lx\n", ra.stage, (unsigned long)ra.hr);
         fflush(stdout);
      }
   }
   if (!ds) {
      snprintf(det, sizeof(det), "dut %s failed hr=0x%08lx", da.stage, (unsigned long)da.hr);
      test_fail("tile_barrier", det);
      goto done;
   }

   cmp_bytes(db.data, exp, TILE_BUF_WORDS * sizeof(uint32_t), &r);
   if (!r.ok) {
      snprintf(det, sizeof(det), "B vs expected word %zu: got 0x%08x want 0x%08x", r.pos / 4u, r.got, r.want);
      ok = 0;
   }
   if (ok) {
      cmp_bytes(da.data, exp, TILE_BUF_WORDS * sizeof(uint32_t), &r);
      if (!r.ok) {
         snprintf(det, sizeof(det), "A vs expected word %zu: got 0x%08x want 0x%08x", r.pos / 4u, r.got, r.want);
         ok = 0;
      }
   }
   if (ok) {
      cmp_bytes(da.data, db.data, TILE_BUF_WORDS * sizeof(uint32_t), &r);
      if (!r.ok) {
         snprintf(det, sizeof(det), "A vs B word %zu: got 0x%08x want 0x%08x", r.pos / 4u, r.got, r.want);
         ok = 0;
      }
   }
   if (ok && rs && da.words == rb_res.words) {
      cmp_bytes(da.data, ra.data, TILE_BUF_WORDS * sizeof(uint32_t), &r);
      if (!r.ok) {
         snprintf(det, sizeof(det), "dut A vs ref word %zu: got 0x%08x want 0x%08x", r.pos / 4u, r.got, r.want);
         ok = 0;
      }
      if (ok) {
         cmp_bytes(db.data, rb_res.data, TILE_BUF_WORDS * sizeof(uint32_t), &r);
         if (!r.ok) {
            snprintf(det, sizeof(det), "dut B vs ref word %zu: got 0x%08x want 0x%08x", r.pos / 4u, r.got, r.want);
            ok = 0;
         }
      }
   }
   if (ok) {
      if (rs) {
         test_pass("tile_barrier", "write via A, TiledResourceBarrier, read via B on the same pool tiles, "
                                   "262144 bytes identical");
      } else {
         tile_ref_only_reason(&tr, &ra, det, sizeof(det));
         test_pass("tile_barrier", det);
      }
   } else {
      test_fail("tile_barrier", det);
   }
done:
   free(da.data);
   free(db.data);
   free(ra.data);
   free(rb_res.data);
   free(exp);
   if (rd) {
      rd->lpVtbl->Release(rd);
   }
   if (wr) {
      wr->lpVtbl->Release(wr);
   }
   tile_release(&tr);
   tile_release(&td);
}

/* ---- 整组 ----------------------------------------------------------------------------------------- */

/* 没有设备时整组记 SKIP（原因由框架给出）。 */
static void
tile_skip_all(const char *why)
{
   static const char *const names[11] = { "tile_caps",        "tile_map_tex2d", "tile_map_buf",    "tile_copy_tiles",
                                          "tile_copy_mappings", "tile_alias",   "tile_resize",     "tile_mips",
                                          "tile_msaa4x",     "tile_rt_uav",    "tile_barrier" };
   for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
      if (probe_only_runs(names[i])) {
         test_skip(names[i], why);
      }
   }
}

static void
t_tile_all(pdev_t *dut, pdev_t *ref)
{
   static const char *const names[11] = { "tile_caps",        "tile_map_tex2d", "tile_map_buf",    "tile_copy_tiles",
                                          "tile_copy_mappings", "tile_alias",   "tile_resize",     "tile_mips",
                                          "tile_msaa4x",     "tile_rt_uav",    "tile_barrier" };
   if (!probe_only_any(names, 11)) {
      return;
   }
   if (probe_only_runs("tile_caps")) {
      t_tile_caps(dut, ref);
   }
   if (probe_only_runs("tile_map_tex2d")) {
      t_tile_map_tex2d(dut, ref);
   }
   if (probe_only_runs("tile_map_buf")) {
      t_tile_map_buf(dut, ref);
   }
   if (probe_only_runs("tile_copy_tiles")) {
      t_tile_copy_tiles(dut, ref);
   }
   if (probe_only_runs("tile_copy_mappings")) {
      t_tile_copy_mappings(dut, ref);
   }
   if (probe_only_runs("tile_alias")) {
      t_tile_alias(dut, ref);
   }
   if (probe_only_runs("tile_resize")) {
      t_tile_resize(dut, ref);
   }
   if (probe_only_runs("tile_mips")) {
      t_tile_mips(dut, ref);
   }
   if (probe_only_runs("tile_msaa4x")) {
      t_tile_msaa4x(dut, ref);
   }
   if (probe_only_runs("tile_rt_uav")) {
      t_tile_rt_uav(dut, ref);
   }
   if (probe_only_runs("tile_barrier")) {
      t_tile_barrier(dut, ref);
   }
}

#endif
