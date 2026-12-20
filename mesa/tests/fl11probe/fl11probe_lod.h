/* gpu-win/mesa/tests/fl11probe/fl11probe_lod.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * fl11probe 的 -lod 子测试：远处纹理的 mip 级选择与阴影图的深度偏移。两条路径出错时，地面上都会
 * 文档：D11-VAL-PFL
 * 出现随距离变化的条纹或同心圆纹，需要分开判定。
 *   mip_rgba    64x64 R8G8B8A8_UNORM，7 级，建纹理时用初始数据给全部级，每级一种纯色；
 *   mip_bc1     同样的 7 级与颜色，格式 BC1_UNORM（4x4、2x2、1x1 三级只有一个块，行距 8 字节）；
 *   depth_bias  D24_UNORM_S8_UINT 与 D32_FLOAT 两种深度目标上，光栅状态的 DepthBias 与
 *               SlopeScaledDepthBias 是否生效、符号是否正确。
 *   depth_bias_line、depth_bias_point
 *               带 DepthBias 的光栅状态下，线图元与点图元不加偏移，同一光栅状态下前后相邻的三角形照常
 *               加偏移。
 *   depth_bias_wireline
 *               同 depth_bias_line，但光栅状态是线框填充：线框三角形的边加偏移，真正的线图元仍不加。
 * 本文件由 fl11probe.c 在框架的公共函数之后包含，直接使用框架的判据行、编译、建资源、读回与
 * 比对函数。负载画在离屏目标上，不建窗口，没有可见画面。
 *
 * mip 两项的布局：64x64 的渲染目标分成 8x8 像素的区域，每个区域一次绘制。纹理坐标在区域内线性
 * 变化，跨度按区域给出，使每像素对应 2^L 个纹素（L = 目标细节级别）。各级颜色单调（红通道随级号
 * 递增），读回区域中心的像素后按红通道反推实际采到的细节级别（三线过滤落在两级之间时得到小数），
 * 再用绿、蓝两个通道核对该颜色确实是相邻两级的混合（级内容错时混出的颜色对不上）。
 *   行 0..2：Sample（隐式细节级别），采样器依次为 ANISOTROPIC（MaxAnisotropy 4、MaxLOD FLT_MAX）、
 *            MIN_MAG_MIP_LINEAR（MaxLOD FLT_MAX）、MIN_MAG_MIP_LINEAR（MaxLOD 0，对照）；
 *   行 3..5：SampleLevel（显式细节级别），采样器同上；
 *   列 0..7：目标细节级别 0、1、1.5、2、3、4、6、8（8 超过最末级 6，按 MaxLOD 与级数夹到 6）；
 *   行 6：  Sample，列 0 用 ANISOTROPIC、列 1 用 MIN_MAG_MIP_LINEAR，纹理坐标在 x 方向的变化率是
 *           y 方向的 4 倍（长轴 16、短轴 4 纹素每像素），模拟斜视的远处地面。
 * 采样器的取值取自开发板上 Unigine Tropics 的调用记录：ANISOTROPIC 与 MIN_MAG_MIP_LINEAR 都是
 * WRAP、MaxLOD = 3.402823e+38，后处理一类采样器 MaxLOD = 0。
 *
 * depth_bias 的布局：64x64 分成 16x16 像素的区域，上两行用 D24 深度目标，下两行用 D32 深度目标。
 * 每个区域画两遍同一几何：第一遍不带偏移、深度函数 ALWAYS、写深度、写红色；第二遍带本区域的偏移、
 * 深度函数 LESS_EQUAL、不写深度、写绿色。偏移为正时第二遍的深度大于第一遍，测试不通过，区域保持
 * 红色；偏移为零或为负时通过，区域变成绿色。六种情形（每行 4 个区域，第二行用前 2 个）：
 *   0 不带偏移（对照，绿）；1 DepthBias +1000（红）；2 DepthBias -1000（绿）；
 *   3 斜面、SlopeScaledDepthBias +2（红）；4 斜面、SlopeScaledDepthBias -2（绿）；
 *   5 斜面、DepthBias 125 与 SlopeScaledDepthBias 2.437707（红；开发板实测：Unigine Tropics 画阴影
 *     图的光栅状态取这组值）。
 * 偏移的计算与"DepthBias 与 SlopeScaledDepthBias 都为 0 时不偏移"的规则见 D3D11.3 功能规范第 15.10 节。
 *
 * depth_bias_line 与 depth_bias_point 的布局：只用 D24 深度目标，第一行的三个 16x16 区域。区域 0 与 2
 * 画全屏三角形（对照），区域 1 画 4 条水平线（经第 2、6、10、14 行像素中心，从第 1 列到第 14 列像素中心）
 * 或 16 个点（第 1、5、9、13 列与第 2、6、10、14 行交点的像素中心）。两遍的做法同 depth_bias：第一遍
 * 不带偏移、ALWAYS、写深度、红色；第二遍 DepthBias +1000、LESS_EQUAL、不写深度、绿色。第二遍只设一次
 * 光栅状态，三个区域依次画三角形、线或点、三角形，使驱动在光栅状态不变、只换图元时也要改偏移开关。
 * 规范第 15.10 节："Depth Bias is not applied to any point or line primitives, except for lines drawn
 * in wireframe mode"，因此期望区域 0 与 2 整块红、区域 1 的图元像素全绿。线两端的像素各家光栅化规则
 * 可以差一个，所以只按像素类别判：区域 1 内不得有红色或其它颜色，指定像素（线取第 2～12 列，点取各点
 * 中心）必须是绿色；被测设备与参照设备各判一遍，不逐像素互比。
 *
 * depth_bias_wireline 的布局同 depth_bias_line，两遍的光栅状态都是 FillMode = WIREFRAME（第一遍不带偏移、
 * 第二遍 DepthBias +1000）。区域 0 与 2 改画一个三条边都在视口内的小三角形（vs_wtri），线框填充时只画边。
 * 同一句规范的后半句 "except for lines drawn in wireframe mode"：线框模式画出的三角形边加偏移，期望边上
 * 的像素红；填充模式只作用于三角形，区域 1 的线图元仍不加偏移，期望绿。对照区域只按类别判：不得有绿色
 * 或其它颜色，下边第 13 行的第 3～12 列与左边第 2 列的第 3～12 行必须是红色，其余像素可以是清屏色。
 */
#ifndef FL11PROBE_LOD_H
#define FL11PROBE_LOD_H

/* -lod 组的开关：main 解析参数时置位。放在本文件里，fl11probe.c 只加注册的几行。 */
static int g_mode_lod;

#define LOD_TEX_DIM 64u   /* 纹理边长 */
#define LOD_TEX_LEVELS 7u /* 64、32、16、8、4、2、1 */
#define LOD_REGION 8u     /* mip 两项的区域边长（像素） */
#define LOD_COLS 8u
#define LOD_ROWS 7u
#define LOD_SQUASH_ROW 6u

/* 每级的颜色按 5:6:5 给出：R5 = 4 * 级号（红通道单调），G6 = 63 - 8 * 级号，B5 取一张不单调的表，
 * 使"采错了级"与"混错了两级"在蓝通道上看得出来。R8G8B8A8 与 BC1 都存同一组颜色（R8G8B8A8 存
 * 5:6:5 展开到 8 位后的值），两种格式读回的期望颜色因而相同。 */
static const uint8_t g_lod_b5[LOD_TEX_LEVELS] = { 25u, 5u, 20u, 10u, 30u, 0u, 15u };

static uint8_t
lod_expand5(uint32_t v)
{
   return (uint8_t)((v << 3) | (v >> 2));
}

static uint8_t
lod_expand6(uint32_t v)
{
   return (uint8_t)((v << 2) | (v >> 4));
}

static void
lod_level_rgb(uint32_t level, uint8_t rgb[3])
{
   rgb[0] = lod_expand5(4u * level);
   rgb[1] = lod_expand6(63u - 8u * level);
   rgb[2] = lod_expand5(g_lod_b5[level]);
}

static uint16_t
lod_level_565(uint32_t level)
{
   return (uint16_t)(((4u * level) << 11) | ((63u - 8u * level) << 5) | g_lod_b5[level]);
}

/* 目标细节级别（列）与各行的采样器、取样方式 */
static const float g_lod_col_lod[LOD_COLS] = { 0.0f, 1.0f, 1.5f, 2.0f, 3.0f, 4.0f, 6.0f, 8.0f };

enum {
   LOD_SAMP_ANISO = 0,   /* ANISOTROPIC，MaxAnisotropy 4，MaxLOD FLT_MAX */
   LOD_SAMP_TRI = 1,     /* MIN_MAG_MIP_LINEAR，MaxLOD FLT_MAX */
   LOD_SAMP_MAXLOD0 = 2, /* MIN_MAG_MIP_LINEAR，MaxLOD 0 */
   LOD_SAMP_N = 3,
};

static const char *const g_lod_samp_tag[LOD_SAMP_N] = { "aniso", "trilinear", "maxlod0" };

/* 一个区域的绘制参数：纹理坐标跨度（u、v）、显式细节级别、采样器、取样方式（0 = Sample，
 * 1 = SampleLevel）。used = 0 的区域不画，保持清屏色。 */
typedef struct {
   int used;
   float ku, kv, lod;
   int samp;
   int level_mode;
} lod_region_t;

static void
lod_region_at(uint32_t row, uint32_t col, lod_region_t *r)
{
   memset(r, 0, sizeof(*r));
   if (row < 6u) {
      const float l = g_lod_col_lod[col];
      /* 区域 8 像素对应纹理坐标跨度 k，每像素 64 * k / 8 = 8k 个纹素，细节级别 = log2(8k) */
      const float k = powf(2.0f, l) / 8.0f;
      r->used = 1;
      r->ku = k;
      r->kv = k;
      r->lod = l;
      r->samp = (int)(row % 3u);
      r->level_mode = row >= 3u;
   } else if (row == LOD_SQUASH_ROW && col < 2u) {
      /* 长轴 16 纹素每像素（细节级别 4），短轴 4 纹素每像素（细节级别 2） */
      r->used = 1;
      r->ku = 2.0f;
      r->kv = 0.5f;
      r->lod = 0.0f;
      r->samp = col == 0u ? LOD_SAMP_ANISO : LOD_SAMP_TRI;
      r->level_mode = 0;
   }
}

/* 区域的期望细节级别区间 [lo, hi]。各向同性的区域按目标值夹到 [0, 6]（MaxLOD 0 的采样器夹到 0），
 * 各向异性的实现可以有差异，ANISOTROPIC 的隐式取样放宽到 ±0.5；斜视的两格只要求落在短轴与长轴
 * 的细节级别之间（各留 0.5）：判定目标是"远处确实用了低的级"，具体的各向异性算法不在判据里。
 * single_level_aniso：被测设备是电脑上的软件屏（-swdll，softpipe）。softpipe 的各向异性过滤只取
 * 一级、不在两级之间混合（sp_tex_sample.c 的 mip_filter_linear_aniso："don't bother interpolating
 * between multiple LODs"），与 D3D11.3 功能规范第 7.18.10 节"各向异性过滤按 LINEAR 选两级"不同；
 * 这时 ANISOTROPIC 各格的下限放到目标值的整数部分。开发板与 WARP 不放宽。 */
static void
lod_expect(uint32_t row, uint32_t col, int single_level_aniso, float *lo, float *hi)
{
   lod_region_t r;
   lod_region_at(row, col, &r);
   if (row == LOD_SQUASH_ROW) {
      *lo = 1.5f;
      *hi = 4.5f;
      return;
   }
   float want = r.samp == LOD_SAMP_MAXLOD0 ? 0.0f : fminf(r.lod, (float)(LOD_TEX_LEVELS - 1u));
   float tol = (r.samp == LOD_SAMP_ANISO && !r.level_mode) ? 0.5f : 0.25f;
   *lo = want - tol;
   *hi = want + tol;
   if (single_level_aniso && r.samp == LOD_SAMP_ANISO) {
      *lo = fminf(*lo, floorf(want));
   }
}

/* 由像素反推细节级别：按红通道找相邻两级 i、i+1 与混合比例 f，返回 i + f；再按绿、蓝两个通道核对
 * 该颜色是这两级按 f 的混合（每通道允许 4 级差，留给混合与舍入）。颜色对不上时 *consistent = 0。 */
static float
lod_decode(const uint8_t *px, int *consistent)
{
   uint8_t c0[3], c1[3];
   float est = 0.0f;
   uint32_t i = 0;
   float f = 0.0f;
   lod_level_rgb(0, c0);
   lod_level_rgb(LOD_TEX_LEVELS - 1u, c1);
   if (px[0] <= c0[0]) {
      i = 0;
      f = 0.0f;
   } else if (px[0] >= c1[0]) {
      i = LOD_TEX_LEVELS - 2u;
      f = 1.0f;
   } else {
      for (i = 0; i + 1u < LOD_TEX_LEVELS; i++) {
         lod_level_rgb(i, c0);
         lod_level_rgb(i + 1u, c1);
         if (px[0] >= c0[0] && px[0] <= c1[0]) {
            f = (float)(px[0] - c0[0]) / (float)(c1[0] - c0[0]);
            break;
         }
      }
   }
   lod_level_rgb(i, c0);
   lod_level_rgb(i + 1u, c1);
   est = (float)i + f;
   *consistent = 1;
   for (int ch = 1; ch < 3; ch++) {
      const float want = (float)c0[ch] + f * ((float)c1[ch] - (float)c0[ch]);
      if (fabsf((float)px[ch] - want) > 4.0f) {
         *consistent = 0;
      }
   }
   return est;
}

/* mip 两项的字节码：test 入口现编一次，两个设备共用 */
static ID3DBlob *g_lod_vs, *g_lod_ps_sample, *g_lod_ps_level, *g_lod_vs_z, *g_lod_ps_z, *g_lod_vs_line, *g_lod_vs_point,
   *g_lod_vs_wtri;

/* 全屏三角盖住整个视口；纹理坐标在视口内从 0 线性变到 cfg.xy，SV_VertexID 出顶点，不绑顶点缓冲 */
#define HLSL_LOD_VS                                                                                                   \
   "cbuffer C : register(b0) { float4 cfg; };\n"                                                                      \
   "struct VO { float4 pos : SV_Position; float2 tc : TEXCOORD0; };\n"                                                \
   "VO vs_lod(uint id : SV_VertexID) {\n"                                                                             \
   "  VO o;\n"                                                                                                        \
   "  float2 v = float2(id == 1 ? 3.0f : -1.0f, id == 2 ? 3.0f : -1.0f);\n"                                           \
   "  o.pos = float4(v, 0.0f, 1.0f);\n"                                                                               \
   "  o.tc = float2(v.x * 0.5f + 0.5f, 0.5f - v.y * 0.5f) * cfg.xy;\n"                                                \
   "  return o;\n}\n"
/* Sample 由硬件按纹理坐标的导数算细节级别；SampleLevel 取常量缓冲给的 cfg.z */
#define HLSL_LOD_PS                                                                                                   \
   "Texture2D t0 : register(t0);\n"                                                                                   \
   "SamplerState s0 : register(s0);\n"                                                                                \
   "cbuffer C : register(b0) { float4 cfg; };\n"                                                                      \
   "float4 ps_sample(float4 p : SV_Position, float2 tc : TEXCOORD0) : SV_Target {\n"                                  \
   "  return t0.Sample(s0, tc);\n}\n"                                                                                 \
   "float4 ps_level(float4 p : SV_Position, float2 tc : TEXCOORD0) : SV_Target {\n"                                   \
   "  return t0.SampleLevel(s0, tc, cfg.z);\n}\n"
/* depth_bias：深度 = zc.x + zc.y * 视口内的 NDC x（zc.y = 0 时是平面），颜色取常量缓冲 */
#define HLSL_LOD_VS_Z                                                                                                 \
   "cbuffer C : register(b0) { float4 zc; float4 col; };\n"                                                           \
   "float4 vs_z(uint id : SV_VertexID) : SV_Position {\n"                                                             \
   "  float2 v = float2(id == 1 ? 3.0f : -1.0f, id == 2 ? 3.0f : -1.0f);\n"                                           \
   "  return float4(v, zc.x + zc.y * v.x, 1.0f);\n}\n"
#define HLSL_LOD_PS_Z                                                                                                 \
   "cbuffer C : register(b0) { float4 zc; float4 col; };\n"                                                           \
   "float4 ps_z(float4 p : SV_Position) : SV_Target { return col; }\n"
/* depth_bias_line / depth_bias_point：16x16 视口内 NDC 每像素 0.125，像素 i 的中心是 -1 + (i + 0.5) * 0.125。
 * vs_line 出 4 条水平线（8 个顶点），vs_point 出 4x4 个点，深度都取 zc.x。
 * vs_wtri 是 depth_bias_wireline 的对照三角形：顶点在像素 (2,13)、(13,13)、(2,2) 的中心，三条边都在视口内，
 * 线框填充时下边（第 13 行）与左边（第 2 列）是完整的水平线与竖直线 */
#define HLSL_LOD_VS_P                                                                                                 \
   "cbuffer C : register(b0) { float4 zc; float4 col; };\n"                                                           \
   "float4 vs_line(uint id : SV_VertexID) : SV_Position {\n"                                                          \
   "  float x = (id & 1u) != 0u ? 0.8125f : -0.8125f;\n"                                                              \
   "  float y = 0.6875f - 0.5f * (float)(id >> 1);\n"                                                                 \
   "  return float4(x, y, zc.x, 1.0f);\n}\n"                                                                          \
   "float4 vs_point(uint id : SV_VertexID) : SV_Position {\n"                                                         \
   "  float x = -0.8125f + 0.5f * (float)(id & 3u);\n"                                                                \
   "  float y = 0.6875f - 0.5f * (float)(id >> 2);\n"                                                                 \
   "  return float4(x, y, zc.x, 1.0f);\n}\n"                                                                          \
   "float4 vs_wtri(uint id : SV_VertexID) : SV_Position {\n"                                                          \
   "  float x = id == 1u ? 0.6875f : -0.6875f;\n"                                                                     \
   "  float y = id == 2u ? 0.6875f : -0.6875f;\n"                                                                     \
   "  return float4(x, y, zc.x, 1.0f);\n}\n"

static void
release_lod_blobs(void)
{
   ID3DBlob **all[8] = { &g_lod_vs,   &g_lod_ps_sample, &g_lod_ps_level, &g_lod_vs_z,
                         &g_lod_ps_z, &g_lod_vs_line,   &g_lod_vs_point, &g_lod_vs_wtri };
   for (int i = 0; i < 8; i++) {
      if (*all[i]) {
         (*all[i])->lpVtbl->Release(*all[i]);
         *all[i] = NULL;
      }
   }
}

/* 当前这一项用哪种纹理格式：mip_rgba = 0，mip_bc1 = 1。负载函数的签名由框架固定，格式经它传入。 */
static int g_lod_bc1;

/* 7 级纹理，全部级用初始数据给出。BC1 每块 8 字节：color0 = color1 = 本级 5:6:5 颜色，索引全 0，
 * 解出来是整块纯色；不足 4x4 的级仍占一个块，行距按块数算（Tropics 的 2048x2048 BC1 末三级同此）。 */
static ID3D11Texture2D *
lod_mk_tex(pdev_t *d, int bc1, HRESULT *err)
{
   static uint8_t store[LOD_TEX_DIM * LOD_TEX_DIM * 4u * 2u];
   D3D11_SUBRESOURCE_DATA sd[LOD_TEX_LEVELS];
   SIZE_T off = 0;
   for (uint32_t l = 0; l < LOD_TEX_LEVELS; l++) {
      const uint32_t dim = LOD_TEX_DIM >> l;
      uint8_t *p = store + off;
      if (bc1) {
         const uint32_t blocks = (dim + 3u) / 4u;
         const uint16_t c = lod_level_565(l);
         for (uint32_t b = 0; b < blocks * blocks; b++) {
            uint8_t *blk = p + (SIZE_T)b * 8u;
            blk[0] = (uint8_t)(c & 0xFFu);
            blk[1] = (uint8_t)(c >> 8);
            blk[2] = (uint8_t)(c & 0xFFu);
            blk[3] = (uint8_t)(c >> 8);
            blk[4] = blk[5] = blk[6] = blk[7] = 0u;
         }
         sd[l].pSysMem = p;
         sd[l].SysMemPitch = blocks * 8u;
         sd[l].SysMemSlicePitch = 0;
         off += (SIZE_T)blocks * blocks * 8u;
      } else {
         uint8_t rgb[3];
         lod_level_rgb(l, rgb);
         for (uint32_t i = 0; i < dim * dim; i++) {
            p[i * 4u + 0u] = rgb[0];
            p[i * 4u + 1u] = rgb[1];
            p[i * 4u + 2u] = rgb[2];
            p[i * 4u + 3u] = 0xFFu;
         }
         sd[l].pSysMem = p;
         sd[l].SysMemPitch = dim * 4u;
         sd[l].SysMemSlicePitch = 0;
         off += (SIZE_T)dim * dim * 4u;
      }
   }
   D3D11_TEXTURE2D_DESC td;
   memset(&td, 0, sizeof(td));
   td.Width = LOD_TEX_DIM;
   td.Height = LOD_TEX_DIM;
   td.MipLevels = LOD_TEX_LEVELS;
   td.ArraySize = 1;
   td.Format = bc1 ? DXGI_FORMAT_BC1_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
   ID3D11Texture2D *tex = NULL;
   *err = d->dev->lpVtbl->CreateTexture2D(d->dev, &td, sd, &tex);
   if (FAILED(*err)) {
      return NULL;
   }
   return tex;
}

static ID3D11SamplerState *
lod_mk_sampler(pdev_t *d, int which, HRESULT *err)
{
   D3D11_SAMPLER_DESC sd;
   memset(&sd, 0, sizeof(sd));
   sd.Filter = which == LOD_SAMP_ANISO ? D3D11_FILTER_ANISOTROPIC : D3D11_FILTER_MIN_MAG_MIP_LINEAR;
   sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
   sd.MaxAnisotropy = which == LOD_SAMP_ANISO ? 4u : 1u;
   sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
   sd.MinLOD = 0.0f;
   sd.MaxLOD = which == LOD_SAMP_MAXLOD0 ? 0.0f : D3D11_FLOAT32_MAX;
   ID3D11SamplerState *s = NULL;
   *err = d->dev->lpVtbl->CreateSamplerState(d->dev, &sd, &s);
   if (FAILED(*err)) {
      return NULL;
   }
   return s;
}

static int
work_lod_mip(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   ID3D11Texture2D *tex = NULL, *rt = NULL;
   ID3D11ShaderResourceView *srv = NULL;
   ID3D11SamplerState *samp[LOD_SAMP_N] = { NULL, NULL, NULL };
   ID3D11Buffer *cb = NULL;
   ID3D11VertexShader *vs = NULL;
   ID3D11PixelShader *ps_s = NULL, *ps_l = NULL;
   ID3D11RasterizerState *rs = NULL;
   ID3D11RenderTargetView *rtv = NULL;
   const float bg[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
   int ok = 0;

   out->wtag = g_lod_bc1 ? "BC1_UNORM" : "R8G8B8A8_UNORM";
   tex = lod_mk_tex(d, g_lod_bc1, err);
   if (!tex) {
      goto done;
   }
   *err = d->dev->lpVtbl->CreateShaderResourceView(d->dev, (ID3D11Resource *)tex, NULL, &srv);
   if (FAILED(*err) || !srv) {
      goto done;
   }
   for (int i = 0; i < LOD_SAMP_N; i++) {
      samp[i] = lod_mk_sampler(d, i, err);
      if (!samp[i]) {
         goto done;
      }
   }
   rt = mk_tex2d(d, DXGI_FORMAT_R8G8B8A8_UNORM, RT_W, RT_H, 1, D3D11_BIND_RENDER_TARGET, NULL, err);
   if (!rt) {
      goto done;
   }
   cb = mk_buffer(d, 16u, D3D11_BIND_CONSTANT_BUFFER, 0, 0, NULL, err);
   if (!cb) {
      goto done;
   }
   vs = mk_vs(d, g_lod_vs, err);
   if (!vs) {
      goto done;
   }
   ps_s = mk_ps(d, g_lod_ps_sample, NULL, err);
   if (!ps_s) {
      goto done;
   }
   ps_l = mk_ps(d, g_lod_ps_level, NULL, err);
   if (!ps_l) {
      goto done;
   }
   if (!pipe_bind_rt(d, rt, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST, vs, ps_s, NULL, bg, &rs, &rtv, err)) {
      goto done;
   }
   d->ctx->lpVtbl->VSSetConstantBuffers(d->ctx, 0, 1, &cb);
   d->ctx->lpVtbl->PSSetConstantBuffers(d->ctx, 0, 1, &cb);
   d->ctx->lpVtbl->PSSetShaderResources(d->ctx, 0, 1, &srv);
   for (uint32_t row = 0; row < LOD_ROWS; row++) {
      for (uint32_t col = 0; col < LOD_COLS; col++) {
         lod_region_t r;
         lod_region_at(row, col, &r);
         if (!r.used) {
            continue;
         }
         D3D11_VIEWPORT vp = { (float)(col * LOD_REGION), (float)(row * LOD_REGION), (float)LOD_REGION,
                               (float)LOD_REGION, 0.0f, 1.0f };
         const float cfg[4] = { r.ku, r.kv, r.lod, 0.0f };
         d->ctx->lpVtbl->UpdateSubresource(d->ctx, (ID3D11Resource *)cb, 0, NULL, cfg, 0, 0);
         d->ctx->lpVtbl->RSSetViewports(d->ctx, 1, &vp);
         d->ctx->lpVtbl->PSSetSamplers(d->ctx, 0, 1, &samp[r.samp]);
         d->ctx->lpVtbl->PSSetShader(d->ctx, r.level_mode ? ps_l : ps_s, NULL, 0);
         d->ctx->lpVtbl->Draw(d->ctx, 3, 0);
      }
   }
   {
      ID3D11ShaderResourceView *null_srv[1] = { NULL };
      ID3D11SamplerState *null_samp[1] = { NULL };
      ID3D11Buffer *null_cb[1] = { NULL };
      d->ctx->lpVtbl->PSSetShaderResources(d->ctx, 0, 1, null_srv);
      d->ctx->lpVtbl->PSSetSamplers(d->ctx, 0, 1, null_samp);
      d->ctx->lpVtbl->VSSetConstantBuffers(d->ctx, 0, 1, null_cb);
      d->ctx->lpVtbl->PSSetConstantBuffers(d->ctx, 0, 1, null_cb);
   }
   pipe_draw_end(d, rs, rtv);
   rs = NULL;
   rtv = NULL;
   out->res[0] = (ID3D11Resource *)rt;
   out->kind[0] = 2;
   out->is3d[0] = 0;
   out->bpp[0] = 4;
   out->n = 1;
   rt = NULL;
   ok = 1;
done:
   if (rs) {
      rs->lpVtbl->Release(rs);
   }
   if (rtv) {
      rtv->lpVtbl->Release(rtv);
   }
   if (ps_l) {
      ps_l->lpVtbl->Release(ps_l);
   }
   if (ps_s) {
      ps_s->lpVtbl->Release(ps_s);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   if (cb) {
      cb->lpVtbl->Release(cb);
   }
   for (int i = 0; i < LOD_SAMP_N; i++) {
      if (samp[i]) {
         samp[i]->lpVtbl->Release(samp[i]);
      }
   }
   if (srv) {
      srv->lpVtbl->Release(srv);
   }
   if (tex) {
      tex->lpVtbl->Release(tex);
   }
   if (rt) {
      rt->lpVtbl->Release(rt);
   }
   return ok;
}

/* 一侧的读回逐区域判：区域中心像素反推的细节级别落在期望区间内，且颜色是相邻两级的混合。
 * 首个不合格的区域写进 det（行、列、采样器、取样方式、反推值、期望区间与像素原值）。 */
static int
lod_check_side(const rb_t *rb, const char *side, int single_level_aniso, char *det, size_t detn)
{
   const size_t want = (SIZE_T)RT_W * RT_H * 4u;
   if (!rb->data || rb->size != want) {
      snprintf(det, detn, "%s readback size %llu, want %llu", side, (unsigned long long)rb->size,
               (unsigned long long)want);
      return 0;
   }
   for (uint32_t row = 0; row < LOD_ROWS; row++) {
      for (uint32_t col = 0; col < LOD_COLS; col++) {
         lod_region_t r;
         float lo, hi, est;
         int consistent;
         lod_region_at(row, col, &r);
         if (!r.used) {
            continue;
         }
         const uint32_t x = col * LOD_REGION + LOD_REGION / 2u;
         const uint32_t y = row * LOD_REGION + LOD_REGION / 2u;
         const uint8_t *px = &rb->data[((SIZE_T)y * RT_W + x) * 4u];
         lod_expect(row, col, single_level_aniso, &lo, &hi);
         est = lod_decode(px, &consistent);
         if (!consistent || est < lo || est > hi) {
            snprintf(det, detn,
                     "%s region row %u col %u (%s, %s, target lod %.2f): sampled lod %.2f, want [%.2f, %.2f]%s; "
                     "pixel (%u,%u,%u)",
                     side, (unsigned)row, (unsigned)col, g_lod_samp_tag[r.samp],
                     r.level_mode ? "SampleLevel" : "Sample", row == LOD_SQUASH_ROW ? 4.0 : (double)r.lod,
                     (double)est, (double)lo, (double)hi,
                     consistent ? "" : ", colour is not a blend of two adjacent levels", (unsigned)px[0],
                     (unsigned)px[1], (unsigned)px[2]);
            return 0;
         }
      }
   }
   return 1;
}

/* 通过时打出被测设备 Sample 三行反推的细节级别，便于对照不同实现的取值 */
static void
lod_summary(const rb_t *rb, char *det, size_t detn)
{
   size_t n = 0;
   n += (size_t)snprintf(det + n, detn - n, "Sample lod per column");
   for (uint32_t row = 0; row < 3u && n < detn; row++) {
      n += (size_t)snprintf(det + n, detn - n, " %s=", g_lod_samp_tag[row]);
      for (uint32_t col = 0; col < LOD_COLS && n < detn; col++) {
         const uint32_t x = col * LOD_REGION + LOD_REGION / 2u;
         const uint32_t y = row * LOD_REGION + LOD_REGION / 2u;
         int consistent;
         const float est = lod_decode(&rb->data[((SIZE_T)y * RT_W + x) * 4u], &consistent);
         n += (size_t)snprintf(det + n, detn - n, "%s%.2f", col ? "/" : "", (double)est);
      }
   }
   if (n < detn) {
      const uint32_t y = LOD_SQUASH_ROW * LOD_REGION + LOD_REGION / 2u;
      int c0, c1;
      const float a = lod_decode(&rb->data[((SIZE_T)y * RT_W + LOD_REGION / 2u) * 4u], &c0);
      const float t = lod_decode(&rb->data[((SIZE_T)y * RT_W + LOD_REGION + LOD_REGION / 2u) * 4u], &c1);
      snprintf(det + n, detn - n, "; squashed 16:4 aniso=%.2f trilinear=%.2f", (double)a, (double)t);
   }
}

static void
t_lod_mip(pdev_t *dut, pdev_t *ref, const char *name, int bc1)
{
   rb_t a[4], b[4];
   char det[400];
   g_lod_bc1 = bc1;
   if (!urun_both(dut, ref, name, work_lod_mip, a, b)) {
      return;
   }
   if (!lod_check_side(&b[0], "ref", 0, det, sizeof(det))) {
      test_fail(name, det);
   } else if (!lod_check_side(&a[0], "dut", g_swdll != NULL, det, sizeof(det))) {
      test_fail(name, det);
   } else {
      lod_summary(&a[0], det, sizeof(det));
      test_pass(name, det);
   }
   free_rbs(a, 1);
   free_rbs(b, 1);
}

/* ---- depth_bias ------------------------------------------------------------------------------------- */

#define LOD_ZREG 16u /* 区域边长（像素） */
#define LOD_ZCASES 6u

typedef struct {
   INT bias;
   float slope;
   float zslope; /* 几何在视口内的深度斜率（NDC x 每单位），0 = 平面 */
   int expect_red;
} lod_zcase_t;

static const lod_zcase_t g_lod_zcases[LOD_ZCASES] = {
   { 0, 0.0f, 0.0f, 0 },          /* 不带偏移：同一几何两遍深度相等，LESS_EQUAL 通过 */
   { 1000, 0.0f, 0.0f, 1 },       /* 常量偏移为正 */
   { -1000, 0.0f, 0.0f, 0 },      /* 常量偏移为负 */
   { 0, 2.0f, 0.1f, 1 },          /* 斜率偏移为正（只给 SlopeScaledDepthBias 也要生效） */
   { 0, -2.0f, 0.1f, 0 },         /* 斜率偏移为负 */
   { 125, 2.437707f, 0.1f, 1 },   /* 开发板实测：Unigine Tropics 画阴影图的光栅状态 */
};

/* 情形 k 在第 depth_idx 个深度目标上的区域原点：每个深度目标占两行，每行 4 个区域 */
static void
lod_zregion(uint32_t depth_idx, uint32_t k, uint32_t *x0, uint32_t *y0)
{
   *x0 = (k % 4u) * LOD_ZREG;
   *y0 = (depth_idx * 2u + k / 4u) * LOD_ZREG;
}

static int
work_lod_zbias(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   static const DXGI_FORMAT zfmt[2] = { DXGI_FORMAT_D24_UNORM_S8_UINT, DXGI_FORMAT_D32_FLOAT };
   ID3D11Texture2D *rt = NULL, *ztex[2] = { NULL, NULL };
   ID3D11DepthStencilView *dsv[2] = { NULL, NULL };
   ID3D11DepthStencilState *ds_write = NULL, *ds_test = NULL;
   ID3D11RasterizerState *rs_case[LOD_ZCASES];
   ID3D11RasterizerState *rs = NULL;
   ID3D11RenderTargetView *rtv = NULL;
   ID3D11Buffer *cb = NULL;
   ID3D11VertexShader *vs = NULL;
   ID3D11PixelShader *ps = NULL;
   const float bg[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
   int ok = 0;

   memset(rs_case, 0, sizeof(rs_case));
   out->wtag = "depth bias";
   rt = mk_tex2d(d, DXGI_FORMAT_R8G8B8A8_UNORM, RT_W, RT_H, 1, D3D11_BIND_RENDER_TARGET, NULL, err);
   if (!rt) {
      goto done;
   }
   for (int i = 0; i < 2; i++) {
      D3D11_TEXTURE2D_DESC td;
      memset(&td, 0, sizeof(td));
      td.Width = RT_W;
      td.Height = RT_H;
      td.MipLevels = 1;
      td.ArraySize = 1;
      td.Format = zfmt[i];
      td.SampleDesc.Count = 1;
      td.Usage = D3D11_USAGE_DEFAULT;
      td.BindFlags = D3D11_BIND_DEPTH_STENCIL;
      *err = d->dev->lpVtbl->CreateTexture2D(d->dev, &td, NULL, &ztex[i]);
      if (FAILED(*err) || !ztex[i]) {
         goto done;
      }
      *err = d->dev->lpVtbl->CreateDepthStencilView(d->dev, (ID3D11Resource *)ztex[i], NULL, &dsv[i]);
      if (FAILED(*err) || !dsv[i]) {
         goto done;
      }
   }
   {
      D3D11_DEPTH_STENCIL_DESC dd;
      memset(&dd, 0, sizeof(dd));
      dd.DepthEnable = TRUE;
      dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
      dd.DepthFunc = D3D11_COMPARISON_ALWAYS;
      *err = d->dev->lpVtbl->CreateDepthStencilState(d->dev, &dd, &ds_write);
      if (FAILED(*err) || !ds_write) {
         goto done;
      }
      dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
      dd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
      *err = d->dev->lpVtbl->CreateDepthStencilState(d->dev, &dd, &ds_test);
      if (FAILED(*err) || !ds_test) {
         goto done;
      }
   }
   for (uint32_t k = 0; k < LOD_ZCASES; k++) {
      D3D11_RASTERIZER_DESC rd;
      memset(&rd, 0, sizeof(rd));
      rd.FillMode = D3D11_FILL_SOLID;
      rd.CullMode = D3D11_CULL_NONE;
      rd.DepthBias = g_lod_zcases[k].bias;
      rd.SlopeScaledDepthBias = g_lod_zcases[k].slope;
      rd.DepthBiasClamp = 0.0f;
      rd.DepthClipEnable = TRUE;
      *err = d->dev->lpVtbl->CreateRasterizerState(d->dev, &rd, &rs_case[k]);
      if (FAILED(*err) || !rs_case[k]) {
         goto done;
      }
   }
   cb = mk_buffer(d, 32u, D3D11_BIND_CONSTANT_BUFFER, 0, 0, NULL, err);
   if (!cb) {
      goto done;
   }
   vs = mk_vs(d, g_lod_vs_z, err);
   if (!vs) {
      goto done;
   }
   ps = mk_ps(d, g_lod_ps_z, NULL, err);
   if (!ps) {
      goto done;
   }
   /* pipe_bind_rt 建的是不带偏移、CULL_NONE 的光栅状态，第一遍就用它 */
   if (!pipe_bind_rt(d, rt, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST, vs, ps, NULL, bg, &rs, &rtv, err)) {
      goto done;
   }
   d->ctx->lpVtbl->VSSetConstantBuffers(d->ctx, 0, 1, &cb);
   d->ctx->lpVtbl->PSSetConstantBuffers(d->ctx, 0, 1, &cb);
   for (uint32_t z = 0; z < 2u; z++) {
      d->ctx->lpVtbl->ClearDepthStencilView(d->ctx, dsv[z], D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
      d->ctx->lpVtbl->OMSetRenderTargets(d->ctx, 1, &rtv, dsv[z]);
      for (uint32_t k = 0; k < LOD_ZCASES; k++) {
         uint32_t x0, y0;
         lod_zregion(z, k, &x0, &y0);
         D3D11_VIEWPORT vp = { (float)x0, (float)y0, (float)LOD_ZREG, (float)LOD_ZREG, 0.0f, 1.0f };
         /* 深度 0.5 + zslope * NDC x：区域内 0.4..0.6（斜面）或 0.5（平面），全在 [0, 1] 内不被裁剪 */
         const float pass1[8] = { 0.5f, g_lod_zcases[k].zslope, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f };
         const float pass2[8] = { 0.5f, g_lod_zcases[k].zslope, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f };
         d->ctx->lpVtbl->RSSetViewports(d->ctx, 1, &vp);
         d->ctx->lpVtbl->UpdateSubresource(d->ctx, (ID3D11Resource *)cb, 0, NULL, pass1, 0, 0);
         d->ctx->lpVtbl->RSSetState(d->ctx, rs);
         d->ctx->lpVtbl->OMSetDepthStencilState(d->ctx, ds_write, 0);
         d->ctx->lpVtbl->Draw(d->ctx, 3, 0);
         d->ctx->lpVtbl->UpdateSubresource(d->ctx, (ID3D11Resource *)cb, 0, NULL, pass2, 0, 0);
         d->ctx->lpVtbl->RSSetState(d->ctx, rs_case[k]);
         d->ctx->lpVtbl->OMSetDepthStencilState(d->ctx, ds_test, 0);
         d->ctx->lpVtbl->Draw(d->ctx, 3, 0);
      }
   }
   {
      ID3D11Buffer *null_cb[1] = { NULL };
      d->ctx->lpVtbl->VSSetConstantBuffers(d->ctx, 0, 1, null_cb);
      d->ctx->lpVtbl->PSSetConstantBuffers(d->ctx, 0, 1, null_cb);
      d->ctx->lpVtbl->OMSetDepthStencilState(d->ctx, NULL, 0);
      d->ctx->lpVtbl->RSSetState(d->ctx, NULL);
   }
   pipe_draw_end(d, rs, rtv);
   rs = NULL;
   rtv = NULL;
   out->res[0] = (ID3D11Resource *)rt;
   out->kind[0] = 2;
   out->is3d[0] = 0;
   out->bpp[0] = 4;
   out->n = 1;
   rt = NULL;
   ok = 1;
done:
   if (rs) {
      rs->lpVtbl->Release(rs);
   }
   if (rtv) {
      rtv->lpVtbl->Release(rtv);
   }
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   if (cb) {
      cb->lpVtbl->Release(cb);
   }
   for (uint32_t k = 0; k < LOD_ZCASES; k++) {
      if (rs_case[k]) {
         rs_case[k]->lpVtbl->Release(rs_case[k]);
      }
   }
   if (ds_test) {
      ds_test->lpVtbl->Release(ds_test);
   }
   if (ds_write) {
      ds_write->lpVtbl->Release(ds_write);
   }
   for (int i = 0; i < 2; i++) {
      if (dsv[i]) {
         dsv[i]->lpVtbl->Release(dsv[i]);
      }
      if (ztex[i]) {
         ztex[i]->lpVtbl->Release(ztex[i]);
      }
   }
   if (rt) {
      rt->lpVtbl->Release(rt);
   }
   return ok;
}

/* 期望图：情形区域按 expect_red 填红或绿，其余为清屏色（不透明黑） */
static void
lod_zexpect(uint8_t *img)
{
   pipe_bg_fill(img);
   for (uint32_t z = 0; z < 2u; z++) {
      for (uint32_t k = 0; k < LOD_ZCASES; k++) {
         uint32_t x0, y0;
         lod_zregion(z, k, &x0, &y0);
         for (uint32_t y = y0; y < y0 + LOD_ZREG; y++) {
            for (uint32_t x = x0; x < x0 + LOD_ZREG; x++) {
               uint8_t *px = &img[((SIZE_T)y * RT_W + x) * 4u];
               px[0] = g_lod_zcases[k].expect_red ? 0xFFu : 0x00u;
               px[1] = g_lod_zcases[k].expect_red ? 0x00u : 0xFFu;
               px[2] = 0x00u;
               px[3] = 0xFFu;
            }
         }
      }
   }
}

static void
t_lod_zbias(pdev_t *dut, pdev_t *ref)
{
   static const char *const zname[2] = { "D24_UNORM_S8_UINT", "D32_FLOAT" };
   rb_t a[4], b[4];
   static uint8_t exp[RT_W * RT_H * 4];
   char det[300];
   lod_zexpect(exp);
   if (!urun_both(dut, ref, "depth_bias", work_lod_zbias, a, b)) {
      return;
   }
   /* 先报被测设备与期望图的第一处差异（落在哪个深度目标、哪种情形），再与参照设备逐像素比 */
   int bad = 0;
   for (uint32_t z = 0; z < 2u && !bad; z++) {
      for (uint32_t k = 0; k < LOD_ZCASES && !bad; k++) {
         uint32_t x0, y0;
         lod_zregion(z, k, &x0, &y0);
         for (uint32_t y = y0; y < y0 + LOD_ZREG && !bad; y++) {
            for (uint32_t x = x0; x < x0 + LOD_ZREG && !bad; x++) {
               const SIZE_T o = ((SIZE_T)y * RT_W + x) * 4u;
               if (a[0].data[o] != exp[o] || a[0].data[o + 1u] != exp[o + 1u]) {
                  snprintf(det, sizeof(det),
                           "dut %s case %u (DepthBias %d, SlopeScaledDepthBias %g, %s): px (%u,%u) is %s, want %s "
                           "(%s)",
                           zname[z], (unsigned)k, (int)g_lod_zcases[k].bias, (double)g_lod_zcases[k].slope,
                           g_lod_zcases[k].zslope != 0.0f ? "sloped" : "flat", (unsigned)x, (unsigned)y,
                           a[0].data[o] ? "red" : a[0].data[o + 1u] ? "green" : "black",
                           g_lod_zcases[k].expect_red ? "red" : "green",
                           g_lod_zcases[k].expect_red ? "bias ignored or sign flipped: second pass passed LESS_EQUAL"
                                                      : "second pass failed LESS_EQUAL");
                  bad = 1;
               }
            }
         }
      }
   }
   if (bad) {
      test_fail("depth_bias", det);
   } else if (pipe_rt_check("depth_bias", &a[0], &b[0], exp, 0)) {
      test_pass("depth_bias",
                "D24 and D32F: +/-1000 units, +/-2 slope, Tropics 125 + 2.437707 slope all biased as expected");
   }
   free_rbs(a, 1);
   free_rbs(b, 1);
}

/* ---- depth_bias_line / depth_bias_point ------------------------------------------------------------------ */

#define LOD_PREGS 3u    /* 区域 0、2：三角形对照；区域 1：线或点 */
#define LOD_PBIAS 1000  /* 第二遍的 DepthBias：D24 上约 6e-5，远大于两遍之间的深度舍入 */

/* 当前这一项的图元；负载函数的签名由框架固定，经它传入。
 *   LOD_PB_LINE      实心填充，区域 1 画线；
 *   LOD_PB_POINT     实心填充，区域 1 画点；
 *   LOD_PB_WIRELINE  两遍都是线框填充（FillMode = WIREFRAME），区域 1 画线，区域 0 与 2 画 vs_wtri 的三角形。
 *                    线框三角形的边是"线框模式画的线"，按规范加偏移；区域 1 的线是真正的线图元，填充模式
 *                    只作用于三角形，线图元仍不加偏移。 */
enum { LOD_PB_LINE = 0, LOD_PB_POINT = 1, LOD_PB_WIRELINE = 2 };
static int g_lod_pbias_kind;

static int
work_lod_pbias(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   ID3D11Texture2D *rt = NULL, *ztex = NULL;
   ID3D11DepthStencilView *dsv = NULL;
   ID3D11DepthStencilState *ds_write = NULL, *ds_test = NULL;
   ID3D11RasterizerState *rs = NULL, *rs_bias = NULL, *rs_wire = NULL;
   ID3D11RenderTargetView *rtv = NULL;
   ID3D11Buffer *cb = NULL;
   ID3D11VertexShader *vs_tri = NULL, *vs_prim = NULL;
   ID3D11PixelShader *ps = NULL;
   const float bg[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
   const int point = g_lod_pbias_kind == LOD_PB_POINT;
   const int wire = g_lod_pbias_kind == LOD_PB_WIRELINE;
   int ok = 0;

   out->wtag = point ? "depth bias points" : wire ? "depth bias lines in wireframe" : "depth bias lines";
   rt = mk_tex2d(d, DXGI_FORMAT_R8G8B8A8_UNORM, RT_W, RT_H, 1, D3D11_BIND_RENDER_TARGET, NULL, err);
   if (!rt) {
      goto done;
   }
   {
      D3D11_TEXTURE2D_DESC td;
      memset(&td, 0, sizeof(td));
      td.Width = RT_W;
      td.Height = RT_H;
      td.MipLevels = 1;
      td.ArraySize = 1;
      td.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
      td.SampleDesc.Count = 1;
      td.Usage = D3D11_USAGE_DEFAULT;
      td.BindFlags = D3D11_BIND_DEPTH_STENCIL;
      *err = d->dev->lpVtbl->CreateTexture2D(d->dev, &td, NULL, &ztex);
      if (FAILED(*err) || !ztex) {
         goto done;
      }
      *err = d->dev->lpVtbl->CreateDepthStencilView(d->dev, (ID3D11Resource *)ztex, NULL, &dsv);
      if (FAILED(*err) || !dsv) {
         goto done;
      }
   }
   {
      D3D11_DEPTH_STENCIL_DESC dd;
      memset(&dd, 0, sizeof(dd));
      dd.DepthEnable = TRUE;
      dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
      dd.DepthFunc = D3D11_COMPARISON_ALWAYS;
      *err = d->dev->lpVtbl->CreateDepthStencilState(d->dev, &dd, &ds_write);
      if (FAILED(*err) || !ds_write) {
         goto done;
      }
      dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
      dd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
      *err = d->dev->lpVtbl->CreateDepthStencilState(d->dev, &dd, &ds_test);
      if (FAILED(*err) || !ds_test) {
         goto done;
      }
   }
   {
      D3D11_RASTERIZER_DESC rd;
      memset(&rd, 0, sizeof(rd));
      rd.FillMode = wire ? D3D11_FILL_WIREFRAME : D3D11_FILL_SOLID;
      rd.CullMode = D3D11_CULL_NONE;
      rd.DepthBias = LOD_PBIAS;
      rd.DepthClipEnable = TRUE;
      *err = d->dev->lpVtbl->CreateRasterizerState(d->dev, &rd, &rs_bias);
      if (FAILED(*err) || !rs_bias) {
         goto done;
      }
      if (wire) {
         /* 线框的第一遍：与第二遍只差偏移，两遍画到的像素相同 */
         rd.DepthBias = 0;
         *err = d->dev->lpVtbl->CreateRasterizerState(d->dev, &rd, &rs_wire);
         if (FAILED(*err) || !rs_wire) {
            goto done;
         }
      }
   }
   cb = mk_buffer(d, 32u, D3D11_BIND_CONSTANT_BUFFER, 0, 0, NULL, err);
   if (!cb) {
      goto done;
   }
   vs_tri = mk_vs(d, wire ? g_lod_vs_wtri : g_lod_vs_z, err);
   if (!vs_tri) {
      goto done;
   }
   vs_prim = mk_vs(d, point ? g_lod_vs_point : g_lod_vs_line, err);
   if (!vs_prim) {
      goto done;
   }
   ps = mk_ps(d, g_lod_ps_z, NULL, err);
   if (!ps) {
      goto done;
   }
   /* pipe_bind_rt 建的是不带偏移、CULL_NONE 的光栅状态，第一遍就用它 */
   if (!pipe_bind_rt(d, rt, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST, vs_tri, ps, NULL, bg, &rs, &rtv, err)) {
      goto done;
   }
   d->ctx->lpVtbl->VSSetConstantBuffers(d->ctx, 0, 1, &cb);
   d->ctx->lpVtbl->PSSetConstantBuffers(d->ctx, 0, 1, &cb);
   d->ctx->lpVtbl->ClearDepthStencilView(d->ctx, dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
   d->ctx->lpVtbl->OMSetRenderTargets(d->ctx, 1, &rtv, dsv);
   for (uint32_t pass = 0; pass < 2u; pass++) {
      /* 深度 0.5（zc.y = 0，三角形是平面）；第一遍红、第二遍绿 */
      const float c[8] = { 0.5f, 0.0f, 0.0f, 0.0f, pass ? 0.0f : 1.0f, pass ? 1.0f : 0.0f, 0.0f, 1.0f };
      d->ctx->lpVtbl->UpdateSubresource(d->ctx, (ID3D11Resource *)cb, 0, NULL, c, 0, 0);
      d->ctx->lpVtbl->RSSetState(d->ctx, pass ? rs_bias : wire ? rs_wire : rs);
      d->ctx->lpVtbl->OMSetDepthStencilState(d->ctx, pass ? ds_test : ds_write, 0);
      for (uint32_t k = 0; k < LOD_PREGS; k++) {
         D3D11_VIEWPORT vp = { (float)(k * LOD_ZREG), 0.0f, (float)LOD_ZREG, (float)LOD_ZREG, 0.0f, 1.0f };
         d->ctx->lpVtbl->RSSetViewports(d->ctx, 1, &vp);
         if (k == 1u) {
            d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, point ? D3D11_PRIMITIVE_TOPOLOGY_POINTLIST
                                                                 : D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
            d->ctx->lpVtbl->VSSetShader(d->ctx, vs_prim, NULL, 0);
            d->ctx->lpVtbl->Draw(d->ctx, point ? 16u : 8u, 0);
         } else {
            d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            d->ctx->lpVtbl->VSSetShader(d->ctx, vs_tri, NULL, 0);
            d->ctx->lpVtbl->Draw(d->ctx, 3, 0);
         }
      }
   }
   {
      ID3D11Buffer *null_cb[1] = { NULL };
      d->ctx->lpVtbl->VSSetConstantBuffers(d->ctx, 0, 1, null_cb);
      d->ctx->lpVtbl->PSSetConstantBuffers(d->ctx, 0, 1, null_cb);
      d->ctx->lpVtbl->OMSetDepthStencilState(d->ctx, NULL, 0);
      d->ctx->lpVtbl->RSSetState(d->ctx, NULL);
   }
   pipe_draw_end(d, rs, rtv);
   rs = NULL;
   rtv = NULL;
   out->res[0] = (ID3D11Resource *)rt;
   out->kind[0] = 2;
   out->is3d[0] = 0;
   out->bpp[0] = 4;
   out->n = 1;
   rt = NULL;
   ok = 1;
done:
   if (rs) {
      rs->lpVtbl->Release(rs);
   }
   if (rtv) {
      rtv->lpVtbl->Release(rtv);
   }
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (vs_prim) {
      vs_prim->lpVtbl->Release(vs_prim);
   }
   if (vs_tri) {
      vs_tri->lpVtbl->Release(vs_tri);
   }
   if (cb) {
      cb->lpVtbl->Release(cb);
   }
   if (rs_bias) {
      rs_bias->lpVtbl->Release(rs_bias);
   }
   if (rs_wire) {
      rs_wire->lpVtbl->Release(rs_wire);
   }
   if (ds_test) {
      ds_test->lpVtbl->Release(ds_test);
   }
   if (ds_write) {
      ds_write->lpVtbl->Release(ds_write);
   }
   if (dsv) {
      dsv->lpVtbl->Release(dsv);
   }
   if (ztex) {
      ztex->lpVtbl->Release(ztex);
   }
   if (rt) {
      rt->lpVtbl->Release(rt);
   }
   return ok;
}

/* 读回像素的类别：清屏色、第一遍的红、第二遍的绿，其余都算错色 */
static const char *
lod_pcolor(const uint8_t *px)
{
   if (px[0] == 0x00u && px[1] == 0x00u && px[2] == 0x00u) {
      return "black";
   }
   if (px[0] == 0xFFu && px[1] == 0x00u && px[2] == 0x00u) {
      return "red";
   }
   if (px[0] == 0x00u && px[1] == 0xFFu && px[2] == 0x00u) {
      return "green";
   }
   return "other";
}

/* 线框对照三角形必须画到的像素：下边第 13 行的第 3～12 列、左边第 2 列的第 3～12 行（端点与斜边留给
 * 光栅化规则的差别） */
static int
lod_pbias_wtri_must_cover(uint32_t x, uint32_t y)
{
   return (y == 13u && x >= 3u && x <= 12u) || (x == 2u && y >= 3u && y <= 12u);
}

/* 线或点区域里必须画到的像素：线取每条线的第 2～12 列（两端留给光栅化规则的差别），点取各点中心 */
static int
lod_pbias_must_cover(int point, uint32_t x, uint32_t y)
{
   if (y % 4u != 2u) {
      return 0;
   }
   return point ? (x % 4u == 1u) : (x >= 2u && x <= 12u);
}

/* 判一侧的读回。对照区域整块红（偏移生效，第二遍未通过）；线框时对照区域只有三角形的边画到，画到的
 * 像素都是红、必须画到的边是红，其余是清屏色。线或点区域不得有红色与错色，必须画到的像素是绿色
 * （偏移不生效，第二遍通过）。失败时把第一处不符写进 det。 */
static int
lod_pbias_judge(const rb_t *rb, const char *side, int kind, char *det, size_t detn)
{
   const int point = kind == LOD_PB_POINT;
   const int wire = kind == LOD_PB_WIRELINE;
   const char *prim = point ? "point" : "line";
   const size_t want = (SIZE_T)RT_W * RT_H * 4u;
   if (!rb->data || rb->size != want) {
      snprintf(det, detn, "%s readback size %llu, want %llu", side, (unsigned long long)rb->size,
               (unsigned long long)want);
      return 0;
   }
   for (uint32_t k = 0; k < LOD_PREGS; k++) {
      const uint32_t x0 = k * LOD_ZREG;
      for (uint32_t y = 0; y < LOD_ZREG; y++) {
         for (uint32_t x = 0; x < LOD_ZREG; x++) {
            const char *got = lod_pcolor(&rb->data[((SIZE_T)y * RT_W + x0 + x) * 4u]);
            if (k != 1u && wire) {
               const int must = lod_pbias_wtri_must_cover(x, y);
               if (!strcmp(got, "green") || !strcmp(got, "other") || (must && strcmp(got, "red") != 0)) {
                  snprintf(det, detn,
                           "%s wireframe triangle region %u (drawn %s the lines, same rasterizer state): px (%u,%u) "
                           "is %s, want %s (DepthBias %d not applied to a wireframe triangle edge)",
                           side, (unsigned)k, k == 0u ? "before" : "after", (unsigned)(x0 + x), (unsigned)y, got,
                           must ? "red" : "red or black", LOD_PBIAS);
                  return 0;
               }
            } else if (k != 1u) {
               if (strcmp(got, "red") != 0) {
                  snprintf(det, detn,
                           "%s triangle region %u (drawn %s the %ss, same rasterizer state): px (%u,%u) is %s, want "
                           "red (DepthBias %d not applied to the triangle)",
                           side, (unsigned)k, k == 0u ? "before" : "after", prim, (unsigned)(x0 + x), (unsigned)y,
                           got, LOD_PBIAS);
                  return 0;
               }
            } else if (!strcmp(got, "red")) {
               snprintf(det, detn, "%s %s region: px (%u,%u) is red, want green (DepthBias %d applied to a %s primitive)",
                        side, prim, (unsigned)(x0 + x), (unsigned)y, LOD_PBIAS, prim);
               return 0;
            } else if (!strcmp(got, "other") || (!strcmp(got, "black") && lod_pbias_must_cover(point, x, y))) {
               snprintf(det, detn, "%s %s region: px (%u,%u) is %s, want green (%s not drawn as expected)", side,
                        prim, (unsigned)(x0 + x), (unsigned)y, got, prim);
               return 0;
            }
         }
      }
   }
   return 1;
}

static void
t_lod_pbias(pdev_t *dut, pdev_t *ref, const char *name, int kind)
{
   rb_t a[4], b[4];
   char det[300];
   g_lod_pbias_kind = kind;
   if (!urun_both(dut, ref, name, work_lod_pbias, a, b)) {
      return;
   }
   if (!lod_pbias_judge(&a[0], "dut", kind, det, sizeof(det)) ||
       !lod_pbias_judge(&b[0], "ref", kind, det, sizeof(det))) {
      test_fail(name, det);
   } else {
      test_pass(name, kind == LOD_PB_POINT
                         ? "D24: DepthBias +1000 skipped on points, applied to the triangles before and after"
                      : kind == LOD_PB_WIRELINE
                         ? "D24 wireframe: DepthBias +1000 skipped on line primitives, applied to the wireframe "
                           "triangle edges before and after"
                         : "D24: DepthBias +1000 skipped on lines, applied to the triangles before and after");
   }
   free_rbs(a, 1);
   free_rbs(b, 1);
}

static void
lod_skip_all(const char *why)
{
   static const char *const names[6] = { "mip_rgba",        "mip_bc1",          "depth_bias",
                                         "depth_bias_line", "depth_bias_point", "depth_bias_wireline" };
   for (int i = 0; i < 6; i++) {
      if (probe_only_runs(names[i])) {
         test_skip(names[i], why);
      }
   }
}

/* -lod 的入口：先编八份字节码，编不出整组 SKIP */
static void
t_lod_all(pdev_t *dut, pdev_t *ref)
{
   g_step = "lod compile";
   g_lod_vs = compile_hlsl(HLSL_LOD_VS, "vs_lod", "vs_5_0");
   g_lod_ps_sample = compile_hlsl(HLSL_LOD_PS, "ps_sample", "ps_5_0");
   g_lod_ps_level = compile_hlsl(HLSL_LOD_PS, "ps_level", "ps_5_0");
   g_lod_vs_z = compile_hlsl(HLSL_LOD_VS_Z, "vs_z", "vs_5_0");
   g_lod_ps_z = compile_hlsl(HLSL_LOD_PS_Z, "ps_z", "ps_5_0");
   g_lod_vs_line = compile_hlsl(HLSL_LOD_VS_P, "vs_line", "vs_5_0");
   g_lod_vs_point = compile_hlsl(HLSL_LOD_VS_P, "vs_point", "vs_5_0");
   g_lod_vs_wtri = compile_hlsl(HLSL_LOD_VS_P, "vs_wtri", "vs_5_0");
   if (!g_lod_vs || !g_lod_ps_sample || !g_lod_ps_level || !g_lod_vs_z || !g_lod_ps_z || !g_lod_vs_line ||
       !g_lod_vs_point || !g_lod_vs_wtri) {
      lod_skip_all("shader compile failed (d3dcompiler_47.dll missing or HLSL rejected)");
      release_lod_blobs();
      return;
   }
   if (probe_only_runs("mip_rgba")) {
      g_step = "mip_rgba";
      t_lod_mip(dut, ref, "mip_rgba", 0);
   }
   if (probe_only_runs("mip_bc1")) {
      g_step = "mip_bc1";
      t_lod_mip(dut, ref, "mip_bc1", 1);
   }
   if (probe_only_runs("depth_bias")) {
      g_step = "depth_bias";
      t_lod_zbias(dut, ref);
   }
   if (probe_only_runs("depth_bias_line")) {
      g_step = "depth_bias_line";
      t_lod_pbias(dut, ref, "depth_bias_line", LOD_PB_LINE);
   }
   if (probe_only_runs("depth_bias_point")) {
      g_step = "depth_bias_point";
      t_lod_pbias(dut, ref, "depth_bias_point", LOD_PB_POINT);
   }
   if (probe_only_runs("depth_bias_wireline")) {
      g_step = "depth_bias_wireline";
      t_lod_pbias(dut, ref, "depth_bias_wireline", LOD_PB_WIRELINE);
   }
   release_lod_blobs();
}

#endif /* FL11PROBE_LOD_H */
