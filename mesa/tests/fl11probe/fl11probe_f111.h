/* gpu-win/mesa/tests/fl11probe/fl11probe_f111.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * fl11probe 的 -f111 子测试的第一组（文档号 D11-VAL-PFL）：各阶段的 UAV 与 64 个槽。
 * 文档：D11-VAL-PFL
 * 每项在本项目设备与 WARP 参照设备上各运行一遍，读回后比对：
 * 第二组在同一套函数上：强制采样数、只绑 UAV 的绘制与 ClearView，见本文件后半的"第二组"。
 *   uavs_vs           顶点着色器对 RWByteAddressBuffer 原子加 1 并按顶点号写值：非索引 30 个顶点 ×
 *                     2 个实例，带索引 12 个索引引用 6 个顶点。
 *   uavs_gs           几何着色器按 SV_PrimitiveID 写；4 个三角形。
 *   uavs_gs_ret       几何着色器把原子旧值经 nointerpolation 输出交给像素着色器：直接绘制。
 *   uavs_gs_ret_idx   同上，带索引的直接绘制。
 *   uavs_gs_ret_ind   同上，DrawInstancedIndirect，数量在 GPU 上。
 *   uavs_vs_ps        同一次绘制里顶点着色器写 u1、像素着色器写 u2，另有 1 个渲染目标。
 *   uavs_vs_indirect  绘制参数由计算着色器写进 DRAWINDIRECT_ARGS 缓冲，两种间接绘制与同参数的直接
 *                     绘制比。
 *   uav64_cs          计算着色器绑 u0～u63 各写自己的槽号。
 *   uav64_om          1 个渲染目标加 u1～u63 的像素着色器同样写。
 *   uav64_counter     u0、u40、u63 三个追加缓冲各追加 64 次，CopyStructureCount 读回计数。
 * 顶点与几何阶段的 UAV、16 个以上的 UAV 槽都是 11_1 的要求：任一侧低于 11_1 时整组 SKIP。
 * 本文件由 fl11probe.c 在框架的公共函数之后包含，直接使用框架的判据行、设备创建、编译、建资源、
 * 读回与比对函数。
 */
#ifndef FL11PROBE_F111_H
#define FL11PROBE_F111_H

/* uavs_vs 与 uavs_vs_indirect 的输出缓冲：1 个调用计数 + 30 个顶点值 + 1 个哨兵 */
#define F111_RAW_WORDS 32u
#define F111_VS_VERTS 30u
#define F111_INDEX_COUNT 12u
/* uavs_gs：12 个顶点 = 4 个三角形，输出缓冲留 8 个字让漏写的元素露出哨兵 */
#define F111_GS_VERTS 12u
#define F111_GS_WORDS 8u
#define F111_GS_RET_SIZE 16u
/* 11_1 的可读写资源槽数；11_0 的上限是 8 */
#define F111_SLOTS 64u

/* uavs_vs 与 uavs_vs_indirect 的顶点着色器：u0 是原始缓冲，[0] 记顶点着色器的调用次数，[1 + 顶点号]
 * 写顶点号的函数值。两个实例写同一处、计数照加，因此计数只反映调用次数。 */
#define HLSL_F111_VS_UAV                                                                                              \
   "RWByteAddressBuffer g_out : register(u0);\n"                                                                      \
   "struct VSOut { float4 pos : SV_Position; };\n"                                                                    \
   "VSOut vs_uav(uint id : SV_VertexID) {\n"                                                                          \
   "  uint prev;\n"                                                                                                   \
   "  g_out.InterlockedAdd(0u, 1u, prev);\n"                                                                          \
   "  g_out.Store((1u + id) * 4u, id * 7u + 3u);\n"                                                                   \
   "  VSOut o;\n"                                                                                                     \
   "  float2 v = float2((id % 3u) == 1u ? 0.5f : -0.5f, (id % 3u) == 2u ? 0.5f : -0.5f);\n"                           \
   "  o.pos = float4(v, 0.0f, 1.0f);\n"                                                                               \
   "  return o;\n"                                                                                                    \
   "}\n"

/* 只出位置的顶点着色器：每三个顶点盖满一次视口，供几何着色器与像素着色器的项使用 */
#define HLSL_F111_VS_ID                                                                                               \
   "struct VSOut { float4 pos : SV_Position; };\n"                                                                    \
   "VSOut vs_id(uint id : SV_VertexID) {\n"                                                                           \
   "  float2 v = float2((id % 3u) == 1u ? 3.0f : -1.0f, (id % 3u) == 2u ? 3.0f : -1.0f);\n"                           \
   "  VSOut o;\n"                                                                                                     \
   "  o.pos = float4(v, 0.0f, 1.0f);\n"                                                                               \
   "  return o;\n"                                                                                                    \
   "}\n"

/* uavs_gs：按图元号写 u0 的一个元素，再把三角形原样送出——有输出才能保证光栅化这一段照常运行 */
#define HLSL_F111_GS_UAV                                                                                              \
   "RWStructuredBuffer<uint> g_out : register(u0);\n"                                                                 \
   "struct GSIn { float4 pos : SV_Position; };\n"                                                                     \
   "struct GSOut { float4 pos : SV_Position; };\n"                                                                    \
   "[maxvertexcount(3)]\n"                                                                                            \
   "void gs_uav(triangle GSIn inp[3], uint pid : SV_PrimitiveID, inout TriangleStream<GSOut> st) {\n"                 \
   "  g_out[pid] = pid * 5u + 1u;\n"                                                                                  \
   "  GSOut o;\n"                                                                                                     \
   "  o.pos = inp[0].pos; st.Append(o);\n"                                                                            \
   "  o.pos = inp[1].pos; st.Append(o);\n"                                                                            \
   "  o.pos = inp[2].pos; st.Append(o);\n"                                                                            \
   "}\n"

/* uavs_gs_ret*：四个互不重叠的象限三角形。GS 把 InterlockedAdd 的旧值经
 * nointerpolation 输出交给 PS；PS 以旧值为下标写 g_seen，主 GS 没转交时四个字全写 0。 */
#define HLSL_F111_VS_GS_QUAD                                                                                          \
   "float2 gs_quad_pos(uint id) {\n"                                                                                  \
   "  uint t = id / 3u, v = id % 3u;\n"                                                                               \
   "  float2 p = t == 0u ? float2(-1.0f, -1.0f) : t == 1u ? float2(0.0f, -1.0f) :\n"                                \
   "             t == 2u ? float2(-1.0f, 0.0f) : float2(0.0f, 0.0f);\n"                                             \
   "  if (v == 1u) p.x += 1.0f;\n"                                                                                    \
   "  if (v == 2u) p.y += 1.0f;\n"                                                                                    \
   "  return p;\n"                                                                                                    \
   "}\n"                                                                                                              \
   "struct VSOut { float4 pos : SV_Position; };\n"                                                                    \
   "VSOut vs_gs_quad(uint id : SV_VertexID) {\n"                                                                      \
   "  VSOut o; o.pos = float4(gs_quad_pos(id), 0.0f, 1.0f); return o;\n"                                            \
   "}\n"
#define HLSL_F111_GS_RET                                                                                              \
   "RWByteAddressBuffer g_count : register(u0);\n"                                                                   \
   "struct GSIn { float4 pos : SV_Position; };\n"                                                                     \
   "struct GSOut { float4 pos : SV_Position; nointerpolation uint ret : TEXCOORD0; };\n"                             \
   "[maxvertexcount(3)]\n"                                                                                            \
   "void gs_ret(triangle GSIn inp[3], inout TriangleStream<GSOut> st) {\n"                                            \
   "  uint r; g_count.InterlockedAdd(0u, 1u, r);\n"                                                                   \
   "  GSOut o; o.ret = r;\n"                                                                                          \
   "  o.pos = inp[0].pos; st.Append(o);\n"                                                                            \
   "  o.pos = inp[1].pos; st.Append(o);\n"                                                                            \
   "  o.pos = inp[2].pos; st.Append(o);\n"                                                                            \
   "}\n"
#define HLSL_F111_PS_RET                                                                                              \
   "RWStructuredBuffer<uint> g_seen : register(u1);\n"                                                               \
   "float4 ps_ret(float4 pos : SV_Position, nointerpolation uint r : TEXCOORD0) : SV_Target {\n"                      \
   "  g_seen[r] = r * 3u + 1u;\n"                                                                                     \
   "  return float4(0.25f, 0.75f, 0.0f, 1.0f);\n"                                                                   \
   "}\n"

/* uavs_vs_ps：顶点着色器写 u1 的结构化缓冲，像素着色器写 u2 的 R32_UINT 纹理并输出常量色 */
#define HLSL_F111_VSPS_VS                                                                                             \
   "RWStructuredBuffer<uint> g_vs : register(u1);\n"                                                                  \
   "struct VSOut { float4 pos : SV_Position; };\n"                                                                    \
   "VSOut vs_vsps(uint id : SV_VertexID) {\n"                                                                         \
   "  g_vs[id] = id * 3u + 1u;\n"                                                                                     \
   "  VSOut o;\n"                                                                                                     \
   "  float2 v = float2((id % 3u) == 1u ? 3.0f : -1.0f, (id % 3u) == 2u ? 3.0f : -1.0f);\n"                           \
   "  o.pos = float4(v, 0.0f, 1.0f);\n"                                                                               \
   "  return o;\n"                                                                                                    \
   "}\n"
#define HLSL_F111_VSPS_PS                                                                                             \
   "RWTexture2D<uint> g_ps : register(u2);\n"                                                                         \
   "float4 ps_vsps(float4 p : SV_Position) : SV_Target {\n"                                                           \
   "  g_ps[uint2((uint)p.x, (uint)p.y)] = (uint)p.x + (uint)p.y * 64u + 7u;\n"                                        \
   "  return float4(0.25f, 0.75f, 0.0f, 1.0f);\n"                                                                     \
   "}\n"
/* uavs_gs 用的常量色像素着色器：几何着色器送出三角形后按常量色写渲染目标 */
#define HLSL_F111_PS_CONST                                                                                            \
   "float4 ps_const() : SV_Target {\n"                                                                                \
   "  return float4(0.25f, 0.75f, 0.0f, 1.0f);\n"                                                                     \
   "}\n"
/* uav64_om：像素着色器绑 u1～u63，各写自己的槽号。资源数组的下标只能是常量，用 [unroll] 展开成 63 条
 * 常量下标的写（fxc 对动态下标报 "array reference cannot be used as an l-value"）。 */
#define HLSL_F111_PS_UAV64                                                                                            \
   "RWStructuredBuffer<uint> g_out[63] : register(u1);\n"                                                             \
   "float4 ps_uav64() : SV_Target {\n"                                                                                \
   "  [unroll] for (uint i = 0u; i < 63u; i++) {\n"                                                                   \
   "    g_out[i][0] = i + 1u;\n"                                                                                      \
   "  }\n"                                                                                                            \
   "  return float4(0.25f, 0.75f, 0.0f, 1.0f);\n"                                                                     \
   "}\n"

/* uavs_vs_indirect 的参数：前 4 个字是 DrawInstancedIndirect 的参数（30 顶点、2 实例），后 5 个字是
 * DrawIndexedInstancedIndirect 的参数（12 索引、1 实例）。直接绘制用同一组数值。 */
#define HLSL_F111_CS_ARGS                                                                                             \
   "RWBuffer<uint> g_args : register(u0);\n"                                                                          \
   "[numthreads(1,1,1)]\n"                                                                                            \
   "void cs_args() {\n"                                                                                               \
   "  g_args[0] = 30u; g_args[1] = 2u; g_args[2] = 0u; g_args[3] = 0u;\n"                                             \
   "  g_args[4] = 12u; g_args[5] = 1u; g_args[6] = 0u; g_args[7] = 0u; g_args[8] = 0u;\n"                             \
   "}\n"

/* uav64_cs：一个线程按展开后的常量下标写 64 个槽，槽 i 的元素写成 i */
#define HLSL_F111_CS_UAV64                                                                                            \
   "RWStructuredBuffer<uint> g_out[64] : register(u0);\n"                                                             \
   "[numthreads(1,1,1)]\n"                                                                                            \
   "void cs_uav64() {\n"                                                                                              \
   "  [unroll] for (uint i = 0u; i < 64u; i++) {\n"                                                                   \
   "    g_out[i][0] = i;\n"                                                                                           \
   "  }\n"                                                                                                            \
   "}\n"

/* uav64_counter：64 个线程各对 u0、u40、u63 追加自己的线程号；三个槽的追加内容都是 0..63 的多重集合 */
#define HLSL_F111_CS_APP                                                                                              \
   "AppendStructuredBuffer<uint> g_app[64] : register(u0);\n"                                                        \
   "[numthreads(64,1,1)]\n"                                                                                           \
   "void cs_app(uint t : SV_GroupThreadID) {\n"                                                                       \
   "  g_app[0u].Append(t);\n"                                                                                         \
   "  g_app[40u].Append(t);\n"                                                                                        \
   "  g_app[63u].Append(t);\n"                                                                                        \
   "}\n"

/* 第二组的两块三角形：左下与右上各一块，斜边的斜率不同，两块之间留出空隙。
 * 顶点顺序写成 id 的判断链：静态数组用变量下标在 fxc 上不一定能编。 */
#define HLSL_F111_VS_TRI                                                                                              \
   "float2 tri_pos(uint id) {\n"                                                                                      \
   "  if (id == 0u) { return float2(-1.0f, -1.0f); }\n"                                                               \
   "  if (id == 1u) { return float2(0.8f, -1.0f); }\n"                                                                \
   "  if (id == 2u) { return float2(-1.0f, 0.6f); }\n"                                                                \
   "  if (id == 3u) { return float2(1.0f, 1.0f); }\n"                                                                 \
   "  if (id == 4u) { return float2(-0.5f, 1.0f); }\n"                                                                \
   "  return float2(1.0f, -0.8f);\n"                                                                                  \
   "}\n"                                                                                                              \
   "struct VSOut { float4 pos : SV_Position; };\n"                                                                    \
   "VSOut vs_tri(uint id : SV_VertexID) {\n"                                                                          \
   "  VSOut o;\n"                                                                                                     \
   "  o.pos = float4(tri_pos(id), 0.0f, 1.0f);\n"                                                                     \
   "  return o;\n"                                                                                                    \
   "}\n"

/* tir_cov：把覆盖位图里置位的位数写到 R32_UINT 渲染目标 */
#define HLSL_F111_PS_COV                                                                                              \
   "uint ps_cov(uint cov : SV_Coverage) : SV_Target {\n"                                                              \
   "  return countbits(cov);\n"                                                                                       \
   "}\n"

/* uavonly_fsc 的主图：不绑渲染目标，把覆盖位数原子加进 u0 的对应纹素 */
#define HLSL_F111_PS_COVONLY                                                                                          \
   "RWTexture2D<uint> g_cov : register(u0);\n"                                                                        \
   "void ps_covonly(float4 p : SV_Position, uint cov : SV_Coverage) {\n"                                              \
   "  uint old;\n"                                                                                                    \
   "  InterlockedAdd(g_cov[uint2((uint)p.x, (uint)p.y)], countbits(cov), old);\n"                                     \
   "}\n"

/* uavonly_fsc 的补丁：视口偏移 (4000,4000)，SV_Position 减去偏移落回 64x64 纹理的左上角 */
#define HLSL_F111_PS_PATCH                                                                                            \
   "RWTexture2D<uint> g_cov : register(u0);\n"                                                                        \
   "void ps_patch(float4 p : SV_Position, uint cov : SV_Coverage) {\n"                                                \
   "  uint old;\n"                                                                                                    \
   "  InterlockedAdd(g_cov[uint2((uint)p.x - 4000u, (uint)p.y - 4000u)], countbits(cov), old);\n"                     \
   "}\n"

static ID3DBlob *g_f111_vs_uav, *g_f111_vs_id, *g_f111_gs_uav, *g_f111_vs_gs_quad, *g_f111_gs_ret,
   *g_f111_ps_ret, *g_f111_vsps_vs, *g_f111_vsps_ps, *g_f111_ps_const, *g_f111_ps_uav64, *g_f111_cs_args,
   *g_f111_cs_uav64, *g_f111_cs_app, *g_f111_vs_tri, *g_f111_ps_cov, *g_f111_ps_covonly, *g_f111_ps_patch;

/* -f111 第一组的十项名字：整组 SKIP 时按这个次序逐项打 */
static const char *const g_f111_test_names[10] = {
   "uavs_vs", "uavs_gs", "uavs_gs_ret", "uavs_gs_ret_idx", "uavs_gs_ret_ind",
   "uavs_vs_ps", "uavs_vs_indirect", "uav64_cs", "uav64_om", "uav64_counter"
};
/* 第二组的四项名字 */
static const char *const g_f111_g2_names[4] = { "tir_cov", "uavonly_fsc", "fsc1_msaa", "clearview" };

static void
f111_skip_g1(const char *detail)
{
   for (int i = 0; i < 10; i++) {
      if (probe_only_runs(g_f111_test_names[i])) {
         test_skip(g_f111_test_names[i], detail);
      }
   }
}

static void
f111_skip_all(const char *detail)
{
   f111_skip_g1(detail);
   for (int i = 0; i < 4; i++) {
      if (probe_only_runs(g_f111_g2_names[i])) {
         test_skip(g_f111_g2_names[i], detail);
      }
   }
}

static void
release_f111_blobs(void)
{
   ID3DBlob **slots[17] = { &g_f111_vs_uav,     &g_f111_vs_id,      &g_f111_gs_uav,
                             &g_f111_vs_gs_quad, &g_f111_gs_ret,     &g_f111_ps_ret,
                             &g_f111_vsps_vs,    &g_f111_vsps_ps,    &g_f111_ps_const,
                             &g_f111_ps_uav64,   &g_f111_cs_args,    &g_f111_cs_uav64,
                             &g_f111_cs_app,     &g_f111_vs_tri,     &g_f111_ps_cov,
                             &g_f111_ps_covonly, &g_f111_ps_patch };
   for (int i = 0; i < 17; i++) {
      if (*slots[i]) {
         (*slots[i])->lpVtbl->Release(*slots[i]);
         *slots[i] = NULL;
      }
   }
}

/* ---- 建资源与绑定辅助 ---------------------------------------------------------------------------------- */

/* 16 位索引缓冲：uavs_vs 与 uavs_vs_indirect 的带索引绘制共用同一份索引（0..5 各两遍） */
static ID3D11Buffer *
f111_mk_index16(pdev_t *d, const uint16_t *idx, UINT n, HRESULT *err)
{
   D3D11_BUFFER_DESC bd;
   D3D11_SUBRESOURCE_DATA sd;
   ID3D11Buffer *buf = NULL;
   memset(&bd, 0, sizeof(bd));
   bd.ByteWidth = n * 2u;
   bd.Usage = D3D11_USAGE_DEFAULT;
   bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
   memset(&sd, 0, sizeof(sd));
   sd.pSysMem = idx;
   *err = d->dev->lpVtbl->CreateBuffer(d->dev, &bd, &sd, &buf);
   if (FAILED(*err)) {
      return NULL;
   }
   return buf;
}

/* 离屏绘制的光栅状态与视口：不剔除（全屏三角的绕序不进判据）、深度裁剪开，视口与探针的渲染目标
 * 同为 64x64。只绑 UAV 的绘制也要拓扑与视口：顶点阶段的写入与视口无关，但拓扑不设时 Draw 不落地。 */
static int
f111_rs(pdev_t *d, ID3D11RasterizerState **prs, HRESULT *err)
{
   D3D11_RASTERIZER_DESC rd;
   memset(&rd, 0, sizeof(rd));
   rd.FillMode = D3D11_FILL_SOLID;
   rd.CullMode = D3D11_CULL_NONE;
   rd.DepthClipEnable = TRUE;
   *err = d->dev->lpVtbl->CreateRasterizerState(d->dev, &rd, prs);
   if (FAILED(*err) || !*prs) {
      return 0;
   }
   {
      const D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)RT_W, (float)RT_H, 0.0f, 1.0f };
      d->ctx->lpVtbl->RSSetState(d->ctx, *prs);
      d->ctx->lpVtbl->RSSetViewports(d->ctx, 1, &vp);
   }
   return 1;
}

/* 绘制收尾：清掉输出合并侧的渲染目标与从槽 0 起的 count 个 UAV，再解绑三个阶段、拓扑、布局与索引
 * 缓冲。工作项之间共用同一台设备上下文，上一项的绑定会留下来（fmt 的多重采样项曾因此读错）。 */
static void
f111_draw_end(pdev_t *d, ID3D11RasterizerState *rs, UINT count)
{
   ID3D11UnorderedAccessView *nul[D3D11_1_UAV_SLOT_COUNT];
   memset(nul, 0, sizeof(nul));
   if (count > D3D11_1_UAV_SLOT_COUNT) {
      count = D3D11_1_UAV_SLOT_COUNT;
   }
   d->ctx->lpVtbl->OMSetRenderTargetsAndUnorderedAccessViews(d->ctx, 0, NULL, NULL, 0, count, nul, NULL);
   d->ctx->lpVtbl->VSSetShader(d->ctx, NULL, NULL, 0);
   d->ctx->lpVtbl->GSSetShader(d->ctx, NULL, NULL, 0);
   d->ctx->lpVtbl->PSSetShader(d->ctx, NULL, NULL, 0);
   d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED);
   d->ctx->lpVtbl->IASetInputLayout(d->ctx, NULL);
   d->ctx->lpVtbl->IASetIndexBuffer(d->ctx, NULL, DXGI_FORMAT_UNKNOWN, 0);
   if (rs) {
      rs->lpVtbl->Release(rs);
   }
}

/* 计算阶段收尾：解绑从槽 0 起的 count 个 UAV。追加与消耗的隐藏计数用 -1（保持）解绑，与框架的
 * cs_unbind_all 同一口径：绑定时给 NULL 会把计数清成 0（WARP 实测）。 */
static void
f111_cs_end(pdev_t *d, UINT count)
{
   ID3D11UnorderedAccessView *nul[D3D11_1_UAV_SLOT_COUNT];
   UINT keep[D3D11_1_UAV_SLOT_COUNT];
   memset(nul, 0, sizeof(nul));
   for (UINT i = 0; i < D3D11_1_UAV_SLOT_COUNT; i++) {
      keep[i] = 0xFFFFFFFFu;
   }
   if (count > D3D11_1_UAV_SLOT_COUNT) {
      count = D3D11_1_UAV_SLOT_COUNT;
   }
   d->ctx->lpVtbl->CSSetUnorderedAccessViews(d->ctx, 0, count, nul, keep);
   d->ctx->lpVtbl->CSSetShader(d->ctx, NULL, NULL, 0);
}

/* 换槽 0 上的 UAV：同一笔绘制序列里换输出缓冲，不必重新设状态 */
static void
f111_set_uav0(pdev_t *d, ID3D11UnorderedAccessView *uav)
{
   ID3D11UnorderedAccessView *uavs[1] = { uav };
   d->ctx->lpVtbl->OMSetRenderTargetsAndUnorderedAccessViews(d->ctx, 0, NULL, NULL, 0, 1, uavs, NULL);
}

/* 只绑一个 UAV、不绑渲染目标的绘制前准备：光栅状态与视口、拓扑、顶点着色器，uav 绑在槽 0。调用方
 * 随后 Draw，再调 f111_draw_end 收尾。 */
static int
f111_begin_uav_only(pdev_t *d, ID3D11UnorderedAccessView *uav, ID3D11VertexShader *vs, ID3D11RasterizerState **prs,
                    HRESULT *err)
{
   if (!f111_rs(d, prs, err)) {
      return 0;
   }
   d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   d->ctx->lpVtbl->VSSetShader(d->ctx, vs, NULL, 0);
   d->ctx->lpVtbl->GSSetShader(d->ctx, NULL, NULL, 0);
   d->ctx->lpVtbl->PSSetShader(d->ctx, NULL, NULL, 0);
   f111_set_uav0(d, uav);
   return 1;
}

/* 把一个单元素的结构化缓冲拷到汇总缓冲的第 elem 个元素处：缓冲的子资源矩形按字节给（左 0、右 4） */
static void
f111_copy_slot(pdev_t *d, ID3D11Buffer *cat, UINT elem, ID3D11Buffer *src)
{
   D3D11_BOX box;
   box.left = 0;
   box.top = 0;
   box.front = 0;
   box.right = 4u;
   box.bottom = 1;
   box.back = 1;
   d->ctx->lpVtbl->CopySubresourceRegion(d->ctx, (ID3D11Resource *)cat, 0, elem * 4u, 0, 0, (ID3D11Resource *)src, 0,
                                         &box);
}

/* ---- 负载 ---------------------------------------------------------------------------------------------- */

/* uavs_vs：先按非索引画 30 个顶点 × 2 个实例（计数应为 60），再按 12 个索引画引用 6 个顶点的索引，
 * 两次写各自的输出缓冲。带索引的调用次数由驱动的顶点缓存决定（每个唯一顶点至少一次、每个索引最多
 * 一次），因此只要求落在 [6, 12]。 */
static int
work_f111_uavs_vs(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   static const uint16_t ind[F111_INDEX_COUNT] = { 0, 1, 2, 3, 4, 5, 0, 1, 2, 3, 4, 5 };
   uint32_t init[F111_RAW_WORDS];
   ID3D11Buffer *buf_a = NULL, *buf_b = NULL, *ib = NULL;
   ID3D11UnorderedAccessView *uav_a = NULL, *uav_b = NULL;
   ID3D11VertexShader *vs = NULL;
   ID3D11RasterizerState *rs = NULL;

   for (uint32_t i = 0; i < F111_RAW_WORDS; i++) {
      init[i] = 0x5A5A5A5Au;
   }
   /* [0] 是调用计数，从 0 起；值区（[1] 起）填哨兵，漏写的顶点看得出来 */
   init[0] = 0u;
   buf_a = mk_buffer(d, sizeof(init), D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS, 0, init,
                     err);
   if (!buf_a) {
      goto fail;
   }
   buf_b = mk_buffer(d, sizeof(init), D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS, 0, init,
                     err);
   if (!buf_b) {
      goto fail;
   }
   uav_a = mk_uav_buf(d, buf_a, DXGI_FORMAT_R32_TYPELESS, D3D11_BUFFER_UAV_FLAG_RAW, F111_RAW_WORDS, err);
   if (!uav_a) {
      goto fail;
   }
   uav_b = mk_uav_buf(d, buf_b, DXGI_FORMAT_R32_TYPELESS, D3D11_BUFFER_UAV_FLAG_RAW, F111_RAW_WORDS, err);
   if (!uav_b) {
      goto fail;
   }
   ib = f111_mk_index16(d, ind, F111_INDEX_COUNT, err);
   if (!ib) {
      goto fail;
   }
   vs = mk_vs(d, g_f111_vs_uav, err);
   if (!vs) {
      goto fail;
   }
   if (!f111_begin_uav_only(d, uav_a, vs, &rs, err)) {
      goto fail;
   }
   d->ctx->lpVtbl->DrawInstanced(d->ctx, F111_VS_VERTS, 2, 0, 0);
   f111_set_uav0(d, uav_b);
   d->ctx->lpVtbl->IASetIndexBuffer(d->ctx, ib, DXGI_FORMAT_R16_UINT, 0);
   d->ctx->lpVtbl->DrawIndexed(d->ctx, F111_INDEX_COUNT, 0, 0);
   f111_draw_end(d, rs, 1);
   rs = NULL;
   vs->lpVtbl->Release(vs);
   ib->lpVtbl->Release(ib);
   uav_b->lpVtbl->Release(uav_b);
   uav_a->lpVtbl->Release(uav_a);
   out->res[0] = (ID3D11Resource *)buf_a;
   out->kind[0] = 0;
   out->res[1] = (ID3D11Resource *)buf_b;
   out->kind[1] = 0;
   out->n = 2;
   return 1;
fail:
   if (rs) {
      rs->lpVtbl->Release(rs);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   if (ib) {
      ib->lpVtbl->Release(ib);
   }
   if (uav_b) {
      uav_b->lpVtbl->Release(uav_b);
   }
   if (uav_a) {
      uav_a->lpVtbl->Release(uav_a);
   }
   if (buf_b) {
      buf_b->lpVtbl->Release(buf_b);
   }
   if (buf_a) {
      buf_a->lpVtbl->Release(buf_a);
   }
   return 0;
}

/* uavs_gs：12 个顶点画 4 个三角形，几何着色器按 SV_PrimitiveID 写 u0 的对应元素。渲染目标只为让
 * 光栅化这一段照常运行，内容不进判据。 */
static int
work_f111_uavs_gs(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   uint32_t init[F111_GS_WORDS];
   ID3D11Texture2D *rt = NULL;
   ID3D11RenderTargetView *rtv = NULL;
   ID3D11Buffer *buf = NULL;
   ID3D11UnorderedAccessView *uav = NULL;
   ID3D11VertexShader *vs = NULL;
   ID3D11GeometryShader *gs = NULL;
   ID3D11PixelShader *ps = NULL;
   ID3D11RasterizerState *rs = NULL;
   const float bg[4] = { 0.0f, 0.0f, 0.0f, 1.0f };

   for (uint32_t i = 0; i < F111_GS_WORDS; i++) {
      init[i] = 0xDEADBEEFu;
   }
   rt = mk_tex2d(d, DXGI_FORMAT_R8G8B8A8_UNORM, RT_W, RT_H, 1, D3D11_BIND_RENDER_TARGET, NULL, err);
   if (!rt) {
      goto fail;
   }
   *err = d->dev->lpVtbl->CreateRenderTargetView(d->dev, (ID3D11Resource *)rt, NULL, &rtv);
   if (FAILED(*err) || !rtv) {
      goto fail;
   }
   buf = mk_buffer(d, sizeof(init), D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4, init, err);
   if (!buf) {
      goto fail;
   }
   uav = mk_uav_buf(d, buf, DXGI_FORMAT_UNKNOWN, 0, F111_GS_WORDS, err);
   if (!uav) {
      goto fail;
   }
   vs = mk_vs(d, g_f111_vs_id, err);
   if (!vs) {
      goto fail;
   }
   gs = mk_gs(d, g_f111_gs_uav, err);
   if (!gs) {
      goto fail;
   }
   ps = mk_ps(d, g_f111_ps_const, NULL, err);
   if (!ps) {
      goto fail;
   }
   if (!f111_rs(d, &rs, err)) {
      goto fail;
   }
   {
      ID3D11UnorderedAccessView *uavs[1] = { uav };
      d->ctx->lpVtbl->ClearRenderTargetView(d->ctx, rtv, bg);
      d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      d->ctx->lpVtbl->VSSetShader(d->ctx, vs, NULL, 0);
      d->ctx->lpVtbl->GSSetShader(d->ctx, gs, NULL, 0);
      d->ctx->lpVtbl->PSSetShader(d->ctx, ps, NULL, 0);
      d->ctx->lpVtbl->OMSetRenderTargetsAndUnorderedAccessViews(d->ctx, 1, &rtv, NULL, 0, 1, uavs, NULL);
      d->ctx->lpVtbl->Draw(d->ctx, F111_GS_VERTS, 0);
   }
   f111_draw_end(d, rs, 1);
   rs = NULL;
   ps->lpVtbl->Release(ps);
   gs->lpVtbl->Release(gs);
   vs->lpVtbl->Release(vs);
   uav->lpVtbl->Release(uav);
   rtv->lpVtbl->Release(rtv);
   /* 渲染目标不读回，建出来只为让绘制经过光栅化；放掉它，输出只剩 UAV 缓冲 */
   rt->lpVtbl->Release(rt);
   out->res[0] = (ID3D11Resource *)buf;
   out->kind[0] = 0;
   out->n = 1;
   return 1;
fail:
   if (rs) {
      rs->lpVtbl->Release(rs);
   }
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (gs) {
      gs->lpVtbl->Release(gs);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   if (uav) {
      uav->lpVtbl->Release(uav);
   }
   if (buf) {
      buf->lpVtbl->Release(buf);
   }
   if (rtv) {
      rtv->lpVtbl->Release(rtv);
   }
   if (rt) {
      rt->lpVtbl->Release(rt);
   }
   return 0;
}

/* uavs_gs_ret*：四个象限三角形的主 GS 各做一次原子加，像素着色器按返回旧值写
 * g_seen。mode 0/1/2 分别是 Draw、DrawIndexed、DrawInstancedIndirect。 */
static int
work_f111_uavs_gs_ret_mode(pdev_t *d, uwork_out_t *out, HRESULT *err, UINT mode)
{
   static const uint16_t indices[F111_GS_VERTS] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 };
   static const uint32_t args_init[4] = { F111_GS_VERTS, 1u, 0u, 0u };
   uint32_t count_init[2] = { 0u, 0xDEADBEEFu };
   uint32_t seen_init[F111_GS_WORDS];
   ID3D11Texture2D *rt = NULL;
   ID3D11RenderTargetView *rtv = NULL;
   ID3D11Buffer *count = NULL, *seen = NULL, *ib = NULL, *args = NULL;
   ID3D11UnorderedAccessView *count_uav = NULL, *seen_uav = NULL;
   ID3D11VertexShader *vs = NULL;
   ID3D11GeometryShader *gs = NULL;
   ID3D11PixelShader *ps = NULL;
   ID3D11RasterizerState *rs = NULL;
   const float bg[4] = { 0.0f, 0.0f, 0.0f, 1.0f };

   for (uint32_t i = 0; i < F111_GS_WORDS; i++) {
      seen_init[i] = 0xDEADBEEFu;
   }
   rt = mk_tex2d(d, DXGI_FORMAT_R8G8B8A8_UNORM, F111_GS_RET_SIZE, F111_GS_RET_SIZE, 1,
                 D3D11_BIND_RENDER_TARGET, NULL, err);
   if (!rt) {
      goto fail;
   }
   *err = d->dev->lpVtbl->CreateRenderTargetView(d->dev, (ID3D11Resource *)rt, NULL, &rtv);
   if (FAILED(*err) || !rtv) {
      goto fail;
   }
   count = mk_buffer(d, sizeof(count_init), D3D11_BIND_UNORDERED_ACCESS,
                     D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS, 0, count_init, err);
   seen = mk_buffer(d, sizeof(seen_init), D3D11_BIND_UNORDERED_ACCESS,
                    D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4, seen_init, err);
   if (!count || !seen) {
      goto fail;
   }
   count_uav = mk_uav_buf(d, count, DXGI_FORMAT_R32_TYPELESS, D3D11_BUFFER_UAV_FLAG_RAW, 2, err);
   seen_uav = mk_uav_buf(d, seen, DXGI_FORMAT_UNKNOWN, 0, F111_GS_WORDS, err);
   if (!count_uav || !seen_uav) {
      goto fail;
   }
   if (mode == 1u) {
      ib = f111_mk_index16(d, indices, F111_GS_VERTS, err);
      if (!ib) {
         goto fail;
      }
   } else if (mode == 2u) {
      args = mk_buffer(d, sizeof(args_init), 0, D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS, 0, args_init, err);
      if (!args) {
         goto fail;
      }
   }
   vs = mk_vs(d, g_f111_vs_gs_quad, err);
   gs = mk_gs(d, g_f111_gs_ret, err);
   ps = mk_ps(d, g_f111_ps_ret, NULL, err);
   if (!vs || !gs || !ps || !f111_rs(d, &rs, err)) {
      goto fail;
   }
   {
      ID3D11UnorderedAccessView *uavs[2] = { count_uav, seen_uav };
      const D3D11_VIEWPORT vp = { 0.0f, 0.0f, F111_GS_RET_SIZE, F111_GS_RET_SIZE, 0.0f, 1.0f };

      d->ctx->lpVtbl->RSSetViewports(d->ctx, 1, &vp);
      d->ctx->lpVtbl->ClearRenderTargetView(d->ctx, rtv, bg);
      d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      d->ctx->lpVtbl->VSSetShader(d->ctx, vs, NULL, 0);
      d->ctx->lpVtbl->GSSetShader(d->ctx, gs, NULL, 0);
      d->ctx->lpVtbl->PSSetShader(d->ctx, ps, NULL, 0);
      d->ctx->lpVtbl->OMSetRenderTargetsAndUnorderedAccessViews(d->ctx, 1, &rtv, NULL, 0, 2, uavs, NULL);
      if (mode == 1u) {
         d->ctx->lpVtbl->IASetIndexBuffer(d->ctx, ib, DXGI_FORMAT_R16_UINT, 0);
         d->ctx->lpVtbl->DrawIndexed(d->ctx, F111_GS_VERTS, 0, 0);
      } else if (mode == 2u) {
         d->ctx->lpVtbl->DrawInstancedIndirect(d->ctx, args, 0);
      } else {
         d->ctx->lpVtbl->Draw(d->ctx, F111_GS_VERTS, 0);
      }
   }
   f111_draw_end(d, rs, 2);
   rs = NULL;
   ps->lpVtbl->Release(ps);
   gs->lpVtbl->Release(gs);
   vs->lpVtbl->Release(vs);
   seen_uav->lpVtbl->Release(seen_uav);
   count_uav->lpVtbl->Release(count_uav);
   if (ib) {
      ib->lpVtbl->Release(ib);
   }
   if (args) {
      args->lpVtbl->Release(args);
   }
   rtv->lpVtbl->Release(rtv);
   rt->lpVtbl->Release(rt);
   out->res[0] = (ID3D11Resource *)count;
   out->kind[0] = 0;
   out->res[1] = (ID3D11Resource *)seen;
   out->kind[1] = 0;
   out->n = 2;
   return 1;
fail:
   if (rs) {
      rs->lpVtbl->Release(rs);
   }
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (gs) {
      gs->lpVtbl->Release(gs);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   if (seen_uav) {
      seen_uav->lpVtbl->Release(seen_uav);
   }
   if (count_uav) {
      count_uav->lpVtbl->Release(count_uav);
   }
   if (args) {
      args->lpVtbl->Release(args);
   }
   if (ib) {
      ib->lpVtbl->Release(ib);
   }
   if (seen) {
      seen->lpVtbl->Release(seen);
   }
   if (count) {
      count->lpVtbl->Release(count);
   }
   if (rtv) {
      rtv->lpVtbl->Release(rtv);
   }
   if (rt) {
      rt->lpVtbl->Release(rt);
   }
   return 0;
}

static int
work_f111_uavs_gs_ret(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   return work_f111_uavs_gs_ret_mode(d, out, err, 0);
}

static int
work_f111_uavs_gs_ret_idx(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   return work_f111_uavs_gs_ret_mode(d, out, err, 1);
}

static int
work_f111_uavs_gs_ret_ind(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   return work_f111_uavs_gs_ret_mode(d, out, err, 2);
}

/* uavs_vs_ps：一次全屏三角的绘制里两个阶段同时写 UAV——顶点着色器写 u1 的结构化缓冲，像素着色器写
 * u2 的 R32_UINT 纹理并输出常量色。渲染目标内容也读回，按每字节容差 1 比。 */
static int
work_f111_uavs_vs_ps(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   uint32_t binit[3] = { 0xDEADBEEFu, 0xDEADBEEFu, 0xDEADBEEFu };
   uint32_t tinit[RT_W * RT_H];
   ID3D11Texture2D *rt = NULL, *ut = NULL;
   ID3D11RenderTargetView *rtv = NULL;
   ID3D11Buffer *vsb = NULL;
   ID3D11UnorderedAccessView *uav1 = NULL, *uav2 = NULL;
   ID3D11VertexShader *vs = NULL;
   ID3D11PixelShader *ps = NULL;
   ID3D11RasterizerState *rs = NULL;
   const float bg[4] = { 0.0f, 0.0f, 0.0f, 1.0f };

   for (uint32_t i = 0; i < (uint32_t)(RT_W * RT_H); i++) {
      tinit[i] = 0xDEADBEEFu;
   }
   rt = mk_tex2d(d, DXGI_FORMAT_R8G8B8A8_UNORM, RT_W, RT_H, 1, D3D11_BIND_RENDER_TARGET, NULL, err);
   if (!rt) {
      goto fail;
   }
   ut = mk_tex2d(d, DXGI_FORMAT_R32_UINT, RT_W, RT_H, 1, D3D11_BIND_UNORDERED_ACCESS, tinit, err);
   if (!ut) {
      goto fail;
   }
   *err = d->dev->lpVtbl->CreateRenderTargetView(d->dev, (ID3D11Resource *)rt, NULL, &rtv);
   if (FAILED(*err) || !rtv) {
      goto fail;
   }
   vsb = mk_buffer(d, sizeof(binit), D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4, binit, err);
   if (!vsb) {
      goto fail;
   }
   uav1 = mk_uav_buf(d, vsb, DXGI_FORMAT_UNKNOWN, 0, 3, err);
   if (!uav1) {
      goto fail;
   }
   uav2 = mk_uav_tex2d(d, ut, err);
   if (!uav2) {
      goto fail;
   }
   vs = mk_vs(d, g_f111_vsps_vs, err);
   if (!vs) {
      goto fail;
   }
   ps = mk_ps(d, g_f111_vsps_ps, NULL, err);
   if (!ps) {
      goto fail;
   }
   if (!f111_rs(d, &rs, err)) {
      goto fail;
   }
   {
      ID3D11UnorderedAccessView *uavs[2] = { uav1, uav2 };
      d->ctx->lpVtbl->ClearRenderTargetView(d->ctx, rtv, bg);
      d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      d->ctx->lpVtbl->VSSetShader(d->ctx, vs, NULL, 0);
      d->ctx->lpVtbl->GSSetShader(d->ctx, NULL, NULL, 0);
      d->ctx->lpVtbl->PSSetShader(d->ctx, ps, NULL, 0);
      d->ctx->lpVtbl->OMSetRenderTargetsAndUnorderedAccessViews(d->ctx, 1, &rtv, NULL, 1, 2, uavs, NULL);
      d->ctx->lpVtbl->Draw(d->ctx, 3, 0);
   }
   f111_draw_end(d, rs, 3);
   rs = NULL;
   ps->lpVtbl->Release(ps);
   vs->lpVtbl->Release(vs);
   uav2->lpVtbl->Release(uav2);
   uav1->lpVtbl->Release(uav1);
   rtv->lpVtbl->Release(rtv);
   out->res[0] = (ID3D11Resource *)vsb;
   out->kind[0] = 0;
   out->res[1] = (ID3D11Resource *)ut;
   out->kind[1] = 2;
   out->is3d[1] = 0;
   out->bpp[1] = 4;
   out->res[2] = (ID3D11Resource *)rt;
   out->kind[2] = 2;
   out->is3d[2] = 0;
   out->bpp[2] = 4;
   out->n = 3;
   return 1;
fail:
   if (rs) {
      rs->lpVtbl->Release(rs);
   }
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   if (uav2) {
      uav2->lpVtbl->Release(uav2);
   }
   if (uav1) {
      uav1->lpVtbl->Release(uav1);
   }
   if (vsb) {
      vsb->lpVtbl->Release(vsb);
   }
   if (rtv) {
      rtv->lpVtbl->Release(rtv);
   }
   if (ut) {
      ut->lpVtbl->Release(ut);
   }
   if (rt) {
      rt->lpVtbl->Release(rt);
   }
   return 0;
}

/* uavs_vs_indirect：参数由计算着色器写进 DRAWINDIRECT_ARGS 缓冲（前 4 字给 DrawInstancedIndirect，
 * 后 5 字给 DrawIndexedInstancedIndirect），随后用同参数直接画一遍。四笔绘制各写一个原始缓冲，判据是
 * 间接与直接一致。 */
static int
work_f111_uavs_vs_indirect(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   static const uint16_t ind[F111_INDEX_COUNT] = { 0, 1, 2, 3, 4, 5, 0, 1, 2, 3, 4, 5 };
   uint32_t init[F111_RAW_WORDS];
   ID3D11Buffer *b_ind_a = NULL, *b_ind_b = NULL, *b_dir_a = NULL, *b_dir_b = NULL, *argsb = NULL, *ib = NULL;
   ID3D11UnorderedAccessView *u_ind_a = NULL, *u_ind_b = NULL, *u_dir_a = NULL, *u_dir_b = NULL, *u_args = NULL;
   ID3D11VertexShader *vs = NULL;
   ID3D11ComputeShader *cs = NULL;
   ID3D11RasterizerState *rs = NULL;
   const UINT arg_words = 9u;

   for (uint32_t i = 0; i < F111_RAW_WORDS; i++) {
      init[i] = 0x5A5A5A5Au;
   }
   /* [0] 是调用计数，从 0 起；值区（[1] 起）填哨兵 */
   init[0] = 0u;
   b_ind_a = mk_buffer(d, sizeof(init), D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS, 0,
                       init, err);
   if (!b_ind_a) {
      goto fail;
   }
   b_ind_b = mk_buffer(d, sizeof(init), D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS, 0,
                       init, err);
   if (!b_ind_b) {
      goto fail;
   }
   b_dir_a = mk_buffer(d, sizeof(init), D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS, 0,
                       init, err);
   if (!b_dir_a) {
      goto fail;
   }
   b_dir_b = mk_buffer(d, sizeof(init), D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS, 0,
                       init, err);
   if (!b_dir_b) {
      goto fail;
   }
   argsb = mk_buffer(d, arg_words * 4u, D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS, 0, NULL,
                     err);
   if (!argsb) {
      goto fail;
   }
   /* 参数缓冲经 R32_UINT 的有类型 UAV 写：DRAWINDIRECT_ARGS 不与结构化 / 原始视图的杂项组合 */
   u_args = mk_uav_buf(d, argsb, DXGI_FORMAT_R32_UINT, 0, arg_words, err);
   if (!u_args) {
      goto fail;
   }
   u_ind_a = mk_uav_buf(d, b_ind_a, DXGI_FORMAT_R32_TYPELESS, D3D11_BUFFER_UAV_FLAG_RAW, F111_RAW_WORDS, err);
   if (!u_ind_a) {
      goto fail;
   }
   u_ind_b = mk_uav_buf(d, b_ind_b, DXGI_FORMAT_R32_TYPELESS, D3D11_BUFFER_UAV_FLAG_RAW, F111_RAW_WORDS, err);
   if (!u_ind_b) {
      goto fail;
   }
   u_dir_a = mk_uav_buf(d, b_dir_a, DXGI_FORMAT_R32_TYPELESS, D3D11_BUFFER_UAV_FLAG_RAW, F111_RAW_WORDS, err);
   if (!u_dir_a) {
      goto fail;
   }
   u_dir_b = mk_uav_buf(d, b_dir_b, DXGI_FORMAT_R32_TYPELESS, D3D11_BUFFER_UAV_FLAG_RAW, F111_RAW_WORDS, err);
   if (!u_dir_b) {
      goto fail;
   }
   ib = f111_mk_index16(d, ind, F111_INDEX_COUNT, err);
   if (!ib) {
      goto fail;
   }
   vs = mk_vs(d, g_f111_vs_uav, err);
   if (!vs) {
      goto fail;
   }
   cs = mk_cs(d, g_f111_cs_args, err);
   if (!cs) {
      goto fail;
   }
   {
      ID3D11UnorderedAccessView *uavs[1] = { u_args };
      d->ctx->lpVtbl->CSSetUnorderedAccessViews(d->ctx, 0, 1, uavs, NULL);
      d->ctx->lpVtbl->CSSetShader(d->ctx, cs, NULL, 0);
      d->ctx->lpVtbl->Dispatch(d->ctx, 1, 1, 1);
   }
   f111_cs_end(d, 1);
   if (!f111_begin_uav_only(d, u_ind_a, vs, &rs, err)) {
      goto fail;
   }
   d->ctx->lpVtbl->DrawInstancedIndirect(d->ctx, argsb, 0);
   f111_set_uav0(d, u_ind_b);
   d->ctx->lpVtbl->IASetIndexBuffer(d->ctx, ib, DXGI_FORMAT_R16_UINT, 0);
   d->ctx->lpVtbl->DrawIndexedInstancedIndirect(d->ctx, argsb, 4u * (UINT)sizeof(UINT));
   f111_set_uav0(d, u_dir_a);
   d->ctx->lpVtbl->IASetIndexBuffer(d->ctx, NULL, DXGI_FORMAT_UNKNOWN, 0);
   d->ctx->lpVtbl->DrawInstanced(d->ctx, F111_VS_VERTS, 2, 0, 0);
   f111_set_uav0(d, u_dir_b);
   d->ctx->lpVtbl->IASetIndexBuffer(d->ctx, ib, DXGI_FORMAT_R16_UINT, 0);
   d->ctx->lpVtbl->DrawIndexed(d->ctx, F111_INDEX_COUNT, 0, 0);
   f111_draw_end(d, rs, 1);
   rs = NULL;
   cs->lpVtbl->Release(cs);
   vs->lpVtbl->Release(vs);
   ib->lpVtbl->Release(ib);
   u_dir_b->lpVtbl->Release(u_dir_b);
   u_dir_a->lpVtbl->Release(u_dir_a);
   u_ind_b->lpVtbl->Release(u_ind_b);
   u_ind_a->lpVtbl->Release(u_ind_a);
   u_args->lpVtbl->Release(u_args);
   argsb->lpVtbl->Release(argsb);
   out->res[0] = (ID3D11Resource *)b_ind_a;
   out->kind[0] = 0;
   out->res[1] = (ID3D11Resource *)b_ind_b;
   out->kind[1] = 0;
   out->res[2] = (ID3D11Resource *)b_dir_a;
   out->kind[2] = 0;
   out->res[3] = (ID3D11Resource *)b_dir_b;
   out->kind[3] = 0;
   out->n = 4;
   return 1;
fail:
   if (rs) {
      rs->lpVtbl->Release(rs);
   }
   if (cs) {
      cs->lpVtbl->Release(cs);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   if (ib) {
      ib->lpVtbl->Release(ib);
   }
   if (u_dir_b) {
      u_dir_b->lpVtbl->Release(u_dir_b);
   }
   if (u_dir_a) {
      u_dir_a->lpVtbl->Release(u_dir_a);
   }
   if (u_ind_b) {
      u_ind_b->lpVtbl->Release(u_ind_b);
   }
   if (u_ind_a) {
      u_ind_a->lpVtbl->Release(u_ind_a);
   }
   if (u_args) {
      u_args->lpVtbl->Release(u_args);
   }
   if (argsb) {
      argsb->lpVtbl->Release(argsb);
   }
   if (b_dir_b) {
      b_dir_b->lpVtbl->Release(b_dir_b);
   }
   if (b_dir_a) {
      b_dir_a->lpVtbl->Release(b_dir_a);
   }
   if (b_ind_b) {
      b_ind_b->lpVtbl->Release(b_ind_b);
   }
   if (b_ind_a) {
      b_ind_a->lpVtbl->Release(b_ind_a);
   }
   return 0;
}

/* uav64_cs：64 个槽各建一个 1 元素的结构化缓冲与视图（同一个缓冲绑到多个槽会被运行时判为重叠，
 * 写不落地），计算着色器按展开后的常量下标把槽号写进对应的槽；随后逐槽拷进一个汇总缓冲再读回。 */
static int
work_f111_uav64_cs(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   uint32_t cat_init[F111_SLOTS];
   uint32_t sent = 0xDEADBEEFu;
   ID3D11Buffer *slot[F111_SLOTS], *cat = NULL;
   ID3D11UnorderedAccessView *uavs[F111_SLOTS];
   ID3D11ComputeShader *cs = NULL;

   memset(slot, 0, sizeof(slot));
   memset(uavs, 0, sizeof(uavs));
   for (uint32_t i = 0; i < F111_SLOTS; i++) {
      cat_init[i] = 0xDEADBEEFu;
   }
   for (uint32_t i = 0; i < F111_SLOTS; i++) {
      slot[i] = mk_buffer(d, 4u, D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4, &sent, err);
      if (!slot[i]) {
         goto fail;
      }
      uavs[i] = mk_uav_buf(d, slot[i], DXGI_FORMAT_UNKNOWN, 0, 1, err);
      if (!uavs[i]) {
         goto fail;
      }
   }
   cat = mk_buffer(d, sizeof(cat_init), 0, 0, 0, cat_init, err);
   if (!cat) {
      goto fail;
   }
   cs = mk_cs(d, g_f111_cs_uav64, err);
   if (!cs) {
      goto fail;
   }
   d->ctx->lpVtbl->CSSetUnorderedAccessViews(d->ctx, 0, F111_SLOTS, uavs, NULL);
   d->ctx->lpVtbl->CSSetShader(d->ctx, cs, NULL, 0);
   d->ctx->lpVtbl->Dispatch(d->ctx, 1, 1, 1);
   f111_cs_end(d, F111_SLOTS);
   for (uint32_t i = 0; i < F111_SLOTS; i++) {
      f111_copy_slot(d, cat, i, slot[i]);
   }
   cs->lpVtbl->Release(cs);
   for (uint32_t i = 0; i < F111_SLOTS; i++) {
      uavs[i]->lpVtbl->Release(uavs[i]);
      slot[i]->lpVtbl->Release(slot[i]);
   }
   out->res[0] = (ID3D11Resource *)cat;
   out->kind[0] = 0;
   out->n = 1;
   return 1;
fail:
   if (cs) {
      cs->lpVtbl->Release(cs);
   }
   if (cat) {
      cat->lpVtbl->Release(cat);
   }
   for (uint32_t i = 0; i < F111_SLOTS; i++) {
      if (uavs[i]) {
         uavs[i]->lpVtbl->Release(uavs[i]);
      }
      if (slot[i]) {
         slot[i]->lpVtbl->Release(slot[i]);
      }
   }
   return 0;
}

/* uav64_om：一个渲染目标加 u1～u63 的像素着色器。与 uav64_cs 相同，槽 1～63 各建一个缓冲与视图，u0
 * 不绑（汇总缓冲的元素 0 停在哨兵上，漏绑或错位时看得出来），画完逐槽拷进汇总缓冲。 */
static int
work_f111_uav64_om(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   const uint32_t slots = F111_SLOTS - 1u;
   uint32_t cat_init[F111_SLOTS];
   uint32_t sent = 0xDEADBEEFu;
   ID3D11Texture2D *rt = NULL;
   ID3D11RenderTargetView *rtv = NULL;
   ID3D11Buffer *slot[F111_SLOTS - 1u], *cat = NULL;
   ID3D11UnorderedAccessView *uavs[F111_SLOTS - 1u];
   ID3D11VertexShader *vs = NULL;
   ID3D11PixelShader *ps = NULL;
   ID3D11RasterizerState *rs = NULL;
   const float bg[4] = { 0.0f, 0.0f, 0.0f, 1.0f };

   memset(slot, 0, sizeof(slot));
   memset(uavs, 0, sizeof(uavs));
   for (uint32_t i = 0; i < F111_SLOTS; i++) {
      cat_init[i] = 0xDEADBEEFu;
   }
   rt = mk_tex2d(d, DXGI_FORMAT_R8G8B8A8_UNORM, RT_W, RT_H, 1, D3D11_BIND_RENDER_TARGET, NULL, err);
   if (!rt) {
      goto fail;
   }
   *err = d->dev->lpVtbl->CreateRenderTargetView(d->dev, (ID3D11Resource *)rt, NULL, &rtv);
   if (FAILED(*err) || !rtv) {
      goto fail;
   }
   for (uint32_t i = 0; i < slots; i++) {
      slot[i] = mk_buffer(d, 4u, D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4, &sent, err);
      if (!slot[i]) {
         goto fail;
      }
      uavs[i] = mk_uav_buf(d, slot[i], DXGI_FORMAT_UNKNOWN, 0, 1, err);
      if (!uavs[i]) {
         goto fail;
      }
   }
   cat = mk_buffer(d, sizeof(cat_init), 0, 0, 0, cat_init, err);
   if (!cat) {
      goto fail;
   }
   vs = mk_vs(d, g_f111_vs_id, err);
   if (!vs) {
      goto fail;
   }
   ps = mk_ps(d, g_f111_ps_uav64, NULL, err);
   if (!ps) {
      goto fail;
   }
   if (!f111_rs(d, &rs, err)) {
      goto fail;
   }
   d->ctx->lpVtbl->ClearRenderTargetView(d->ctx, rtv, bg);
   d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   d->ctx->lpVtbl->VSSetShader(d->ctx, vs, NULL, 0);
   d->ctx->lpVtbl->GSSetShader(d->ctx, NULL, NULL, 0);
   d->ctx->lpVtbl->PSSetShader(d->ctx, ps, NULL, 0);
   d->ctx->lpVtbl->OMSetRenderTargetsAndUnorderedAccessViews(d->ctx, 1, &rtv, NULL, 1, slots, uavs, NULL);
   d->ctx->lpVtbl->Draw(d->ctx, 3, 0);
   f111_draw_end(d, rs, F111_SLOTS);
   rs = NULL;
   for (uint32_t i = 0; i < slots; i++) {
      f111_copy_slot(d, cat, i + 1u, slot[i]);
   }
   ps->lpVtbl->Release(ps);
   vs->lpVtbl->Release(vs);
   for (uint32_t i = 0; i < slots; i++) {
      uavs[i]->lpVtbl->Release(uavs[i]);
      slot[i]->lpVtbl->Release(slot[i]);
   }
   rtv->lpVtbl->Release(rtv);
   rt->lpVtbl->Release(rt);
   out->res[0] = (ID3D11Resource *)cat;
   out->kind[0] = 0;
   out->n = 1;
   return 1;
fail:
   if (rs) {
      rs->lpVtbl->Release(rs);
   }
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   if (cat) {
      cat->lpVtbl->Release(cat);
   }
   for (uint32_t i = 0; i < slots; i++) {
      if (uavs[i]) {
         uavs[i]->lpVtbl->Release(uavs[i]);
      }
      if (slot[i]) {
         slot[i]->lpVtbl->Release(slot[i]);
      }
   }
   if (rtv) {
      rtv->lpVtbl->Release(rtv);
   }
   if (rt) {
      rt->lpVtbl->Release(rt);
   }
   return 0;
}

/* uav64_counter：u0、u40、u63 三个追加缓冲各追加 64 项，CopyStructureCount 把三个隐藏计数读到同一
 * 个 16 字节缓冲的 0、4、8 三个偏移；第 4 个字是未动的哨兵。 */
static int
work_f111_uav64_counter(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   static const uint32_t cnt_init[4] = { 0x5A5A5A01u, 0x5A5A5A02u, 0x5A5A5A03u, 0x5A5A5A04u };
   uint32_t init[F111_SLOTS];
   ID3D11Buffer *app0 = NULL, *app40 = NULL, *app63 = NULL, *cnt = NULL;
   ID3D11UnorderedAccessView *uav_slots[F111_SLOTS];
   ID3D11UnorderedAccessView *u0 = NULL, *u40 = NULL, *u63 = NULL;
   ID3D11ComputeShader *cs = NULL;

   memset(uav_slots, 0, sizeof(uav_slots));
   for (uint32_t i = 0; i < F111_SLOTS; i++) {
      init[i] = 0xCDCDCDCDu;
   }
   app0 = mk_buffer(d, sizeof(init), D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4, init, err);
   if (!app0) {
      goto fail;
   }
   app40 = mk_buffer(d, sizeof(init), D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4, init,
                     err);
   if (!app40) {
      goto fail;
   }
   app63 = mk_buffer(d, sizeof(init), D3D11_BIND_UNORDERED_ACCESS, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4, init,
                     err);
   if (!app63) {
      goto fail;
   }
   cnt = mk_buffer(d, sizeof(cnt_init), D3D11_BIND_UNORDERED_ACCESS, 0, 0, cnt_init, err);
   if (!cnt) {
      goto fail;
   }
   u0 = mk_uav_buf(d, app0, DXGI_FORMAT_UNKNOWN, D3D11_BUFFER_UAV_FLAG_APPEND, F111_SLOTS, err);
   if (!u0) {
      goto fail;
   }
   u40 = mk_uav_buf(d, app40, DXGI_FORMAT_UNKNOWN, D3D11_BUFFER_UAV_FLAG_APPEND, F111_SLOTS, err);
   if (!u40) {
      goto fail;
   }
   u63 = mk_uav_buf(d, app63, DXGI_FORMAT_UNKNOWN, D3D11_BUFFER_UAV_FLAG_APPEND, F111_SLOTS, err);
   if (!u63) {
      goto fail;
   }
   cs = mk_cs(d, g_f111_cs_app, err);
   if (!cs) {
      goto fail;
   }
   uav_slots[0] = u0;
   uav_slots[40] = u40;
   uav_slots[63] = u63;
   d->ctx->lpVtbl->CSSetUnorderedAccessViews(d->ctx, 0, F111_SLOTS, uav_slots, NULL);
   d->ctx->lpVtbl->CSSetShader(d->ctx, cs, NULL, 0);
   d->ctx->lpVtbl->Dispatch(d->ctx, 1, 1, 1);
   f111_cs_end(d, F111_SLOTS);
   d->ctx->lpVtbl->CopyStructureCount(d->ctx, cnt, 0, u0);
   d->ctx->lpVtbl->CopyStructureCount(d->ctx, cnt, 4u, u40);
   d->ctx->lpVtbl->CopyStructureCount(d->ctx, cnt, 8u, u63);
   cs->lpVtbl->Release(cs);
   u63->lpVtbl->Release(u63);
   u40->lpVtbl->Release(u40);
   u0->lpVtbl->Release(u0);
   out->res[0] = (ID3D11Resource *)app0;
   out->kind[0] = 0;
   out->res[1] = (ID3D11Resource *)app40;
   out->kind[1] = 0;
   out->res[2] = (ID3D11Resource *)app63;
   out->kind[2] = 0;
   out->res[3] = (ID3D11Resource *)cnt;
   out->kind[3] = 0;
   out->n = 4;
   return 1;
fail:
   if (cs) {
      cs->lpVtbl->Release(cs);
   }
   if (u63) {
      u63->lpVtbl->Release(u63);
   }
   if (u40) {
      u40->lpVtbl->Release(u40);
   }
   if (u0) {
      u0->lpVtbl->Release(u0);
   }
   if (cnt) {
      cnt->lpVtbl->Release(cnt);
   }
   if (app63) {
      app63->lpVtbl->Release(app63);
   }
   if (app40) {
      app40->lpVtbl->Release(app40);
   }
   if (app0) {
      app0->lpVtbl->Release(app0);
   }
   return 0;
}

/* ---- 判据项 -------------------------------------------------------------------------------------------- */

/* 逐字比一段，失败时把字下标与两边的值写进 det（计数与值区分开核对时用） */
static int
f111_cmp_words(const uint32_t *a, const uint32_t *b, size_t n, size_t base, const char *what, char *det, size_t detn)
{
   size_t pos = 0;
   uint32_t got = 0, want = 0;
   if (cmp_words_exact(a + base, b + base, n, &pos, &got, &want)) {
      return 1;
   }
   snprintf(det, detn, "%s word %zu: got 0x%08x want 0x%08x", what, base + pos, got, want);
   return 0;
}

/* 一侧的缓冲字对固定期望值比（长度由调用方核过） */
static int
f111_words_expect(const uint32_t *a, const uint32_t *exp, size_t n, size_t base, const char *what, char *det,
                  size_t detn)
{
   size_t pos = 0;
   uint32_t got = 0, want = 0;
   if (cmp_words_exact(a + base, exp + base, n, &pos, &got, &want)) {
      return 1;
   }
   snprintf(det, detn, "%s word %zu: got 0x%08x want 0x%08x (expected)", what, base + pos, got, want);
   return 0;
}

/* uavs_vs：非索引绘制的计数必须恰为 60；带索引的调用次数由驱动的顶点缓存决定，两侧各在 [6, 12]；
 * 其余字逐位相同。 */
static void
t_f111_uavs_vs(pdev_t *dut, pdev_t *ref)
{
   rb_t ad[4], bd[4];
   char det[260];
   const size_t bytes = (size_t)F111_RAW_WORDS * sizeof(uint32_t);
   int ok = 1;

   if (!urun_both(dut, ref, "uavs_vs", work_f111_uavs_vs, ad, bd)) {
      return;
   }
   if (ad[0].size != bytes || bd[0].size != bytes || ad[1].size != bytes || bd[1].size != bytes) {
      snprintf(det, sizeof(det), "size dut=%llu/%llu ref=%llu/%llu, want %llu",
               (unsigned long long)ad[0].size, (unsigned long long)ad[1].size, (unsigned long long)bd[0].size,
               (unsigned long long)bd[1].size, (unsigned long long)bytes);
      test_fail("uavs_vs", det);
      free_rbs(ad, 2);
      free_rbs(bd, 2);
      return;
   }
   {
      const uint32_t *d0 = (const uint32_t *)ad[0].data, *r0 = (const uint32_t *)bd[0].data;
      const uint32_t *d1 = (const uint32_t *)ad[1].data, *r1 = (const uint32_t *)bd[1].data;
      if (!f111_cmp_words(d0, r0, F111_VS_VERTS, 1, "dut vs ref non-indexed value", det, sizeof(det))) {
         ok = 0;
      } else if (!f111_cmp_words(d1, r1, 6u, 1, "dut vs ref indexed value", det, sizeof(det))) {
         ok = 0;
      } else if (d0[0] != 60u || r0[0] != 60u) {
         snprintf(det, sizeof(det), "non-indexed count dut=%u ref=%u, want 60", d0[0], r0[0]);
         ok = 0;
      } else if (d1[0] < 6u || d1[0] > 12u) {
         snprintf(det, sizeof(det), "indexed count dut=%u, want in [6, 12]", d1[0]);
         ok = 0;
      } else if (r1[0] < 6u || r1[0] > 12u) {
         snprintf(det, sizeof(det), "indexed count ref=%u, want in [6, 12]", r1[0]);
         ok = 0;
      }
   }
   if (ok) {
      test_pass("uavs_vs", "30x2 non-indexed calls = 60; indexed calls in [6, 12]; values bitwise identical");
   } else {
      test_fail("uavs_vs", det);
   }
   free_rbs(ad, 2);
   free_rbs(bd, 2);
}

/* uavs_gs：图元号 0..3 各写一个元素，其余元素停在哨兵；两侧与期望值都逐位相同 */
static void
t_f111_uavs_gs(pdev_t *dut, pdev_t *ref)
{
   rb_t ad[4], bd[4];
   uint32_t exp[F111_GS_WORDS];
   char det[260];
   const size_t bytes = (size_t)F111_GS_WORDS * sizeof(uint32_t);
   int ok = 1;

   for (uint32_t i = 0; i < F111_GS_WORDS; i++) {
      exp[i] = 0xDEADBEEFu;
   }
   for (uint32_t p = 0; p < F111_GS_VERTS / 3u; p++) {
      exp[p] = p * 5u + 1u;
   }
   if (!urun_both(dut, ref, "uavs_gs", work_f111_uavs_gs, ad, bd)) {
      return;
   }
   if (ad[0].size != bytes || bd[0].size != bytes) {
      snprintf(det, sizeof(det), "size dut=%llu ref=%llu, want %llu", (unsigned long long)ad[0].size,
               (unsigned long long)bd[0].size, (unsigned long long)bytes);
      test_fail("uavs_gs", det);
      free_rbs(ad, 1);
      free_rbs(bd, 1);
      return;
   }
   {
      const uint32_t *d = (const uint32_t *)ad[0].data, *r = (const uint32_t *)bd[0].data;
      if (!f111_cmp_words(d, r, F111_GS_WORDS, 0, "dut vs ref", det, sizeof(det))) {
         ok = 0;
      } else if (!f111_words_expect(d, exp, F111_GS_WORDS, 0, "dut", det, sizeof(det))) {
         ok = 0;
      }
   }
   if (ok) {
      test_pass("uavs_gs", "4 primitive ids written by the geometry shader, 8 words identical");
   } else {
      test_fail("uavs_gs", det);
   }
   free_rbs(ad, 1);
   free_rbs(bd, 1);
}

/* uavs_gs_ret*：g_count = {4, 哨兵}，g_seen 前四字 = {1, 4, 7, 10}。
 * 先比 DUT 与 WARP，失败行给出两块缓冲中第一处不同的字下标和两侧的值。 */
static void
t_f111_uavs_gs_ret_mode(pdev_t *dut, pdev_t *ref, const char *name, uwork_fn work)
{
   static const uint32_t expected_count[2] = { 4u, 0xDEADBEEFu };
   rb_t ad[4], bd[4];
   uint32_t expected_seen[F111_GS_WORDS];
   char det[260];
   int ok = 1;

   for (uint32_t i = 0; i < F111_GS_WORDS; i++) {
      expected_seen[i] = i < 4u ? i * 3u + 1u : 0xDEADBEEFu;
   }
   if (!urun_both(dut, ref, name, work, ad, bd)) {
      return;
   }
   if (ad[0].size != 8u || bd[0].size != 8u || ad[1].size != F111_GS_WORDS * 4u ||
       bd[1].size != F111_GS_WORDS * 4u) {
      snprintf(det, sizeof(det), "size dut=%llu/%llu ref=%llu/%llu, want 8/%u",
               (unsigned long long)ad[0].size, (unsigned long long)ad[1].size,
               (unsigned long long)bd[0].size, (unsigned long long)bd[1].size, F111_GS_WORDS * 4u);
      test_fail(name, det);
      free_rbs(ad, 2);
      free_rbs(bd, 2);
      return;
   }
   for (uint32_t b = 0; b < 2u; b++) {
      const uint32_t words = b == 0u ? 2u : F111_GS_WORDS;
      const uint32_t *d = (const uint32_t *)ad[b].data;
      const uint32_t *r = (const uint32_t *)bd[b].data;
      const uint32_t *exp = b == 0u ? expected_count : expected_seen;

      if (!f111_cmp_words(d, r, words, 0, b == 0u ? "dut vs ref g_count" : "dut vs ref g_seen",
                          det, sizeof(det)) ||
          !f111_words_expect(d, exp, words, 0, b == 0u ? "dut g_count" : "dut g_seen", det,
                             sizeof(det))) {
         ok = 0;
         break;
      }
   }
   if (ok) {
      test_pass(name, "main GS atomic returns 0..3 reach PS; count and seen buffers match WARP");
   } else {
      test_fail(name, det);
   }
   free_rbs(ad, 2);
   free_rbs(bd, 2);
}

static void
t_f111_uavs_gs_ret(pdev_t *dut, pdev_t *ref)
{
   t_f111_uavs_gs_ret_mode(dut, ref, "uavs_gs_ret", work_f111_uavs_gs_ret);
}

static void
t_f111_uavs_gs_ret_idx(pdev_t *dut, pdev_t *ref)
{
   t_f111_uavs_gs_ret_mode(dut, ref, "uavs_gs_ret_idx", work_f111_uavs_gs_ret_idx);
}

static void
t_f111_uavs_gs_ret_ind(pdev_t *dut, pdev_t *ref)
{
   t_f111_uavs_gs_ret_mode(dut, ref, "uavs_gs_ret_ind", work_f111_uavs_gs_ret_ind);
}

/* uavs_vs_ps：u1 的 3 个元素、u2 的 4096 个纹素逐位相同；渲染目标按每字节容差 1 与参照比，并与
 * 常量色 (0.25, 0.75, 0, 1) 的 UNORM 字节比 */
static void
t_f111_uavs_vs_ps(pdev_t *dut, pdev_t *ref)
{
   rb_t ad[4], bd[4];
   uint32_t eu1[3];
   static uint32_t eu2[RT_W * RT_H];
   uint8_t ert[RT_W * RT_H * 4u];
   char det[260];
   cmp_t r;
   const size_t rt_bytes = (size_t)RT_W * RT_H * 4u;
   int ok = 1;

   for (uint32_t i = 0; i < 3u; i++) {
      eu1[i] = i * 3u + 1u;
   }
   for (uint32_t i = 0; i < (uint32_t)(RT_W * RT_H); i++) {
      eu2[i] = (i % RT_W) + (i / RT_W) * 64u + 7u;
   }
   /* 常量色按 UNORM 的字节：0.25 -> 0x40、0.75 -> 0xBF、0 -> 0x00、1 -> 0xFF，都不是半格值 */
   for (size_t i = 0; i < (size_t)RT_W * RT_H; i++) {
      ert[i * 4u + 0u] = 0x40u;
      ert[i * 4u + 1u] = 0xBFu;
      ert[i * 4u + 2u] = 0x00u;
      ert[i * 4u + 3u] = 0xFFu;
   }
   if (!urun_both(dut, ref, "uavs_vs_ps", work_f111_uavs_vs_ps, ad, bd)) {
      return;
   }
   if (ad[0].size != sizeof(eu1) || bd[0].size != sizeof(eu1) || ad[1].size != sizeof(eu2) ||
       bd[1].size != sizeof(eu2) || ad[2].size != rt_bytes || bd[2].size != rt_bytes) {
      snprintf(det, sizeof(det), "size dut=%llu/%llu/%llu ref=%llu/%llu/%llu", (unsigned long long)ad[0].size,
               (unsigned long long)ad[1].size, (unsigned long long)ad[2].size, (unsigned long long)bd[0].size,
               (unsigned long long)bd[1].size, (unsigned long long)bd[2].size);
      test_fail("uavs_vs_ps", det);
      free_rbs(ad, 3);
      free_rbs(bd, 3);
      return;
   }
   {
      const uint32_t *d1 = (const uint32_t *)ad[0].data, *r1 = (const uint32_t *)bd[0].data;
      const uint32_t *d2 = (const uint32_t *)ad[1].data, *r2 = (const uint32_t *)bd[1].data;
      if (!f111_cmp_words(d1, r1, 3u, 0, "dut vs ref u1", det, sizeof(det))) {
         ok = 0;
      } else if (!f111_words_expect(d1, eu1, 3u, 0, "dut u1", det, sizeof(det))) {
         ok = 0;
      } else if (!f111_cmp_words(d2, r2, RT_W * RT_H, 0, "dut vs ref u2", det, sizeof(det))) {
         ok = 0;
      } else if (!f111_words_expect(d2, eu2, RT_W * RT_H, 0, "dut u2", det, sizeof(det))) {
         ok = 0;
      } else if (cmp_bytes_tol(ad[2].data, bd[2].data, rt_bytes, 1, &r), !r.ok) {
         snprintf(det, sizeof(det), "rt dut vs ref px (%u,%u) ch %u: got 0x%02x want 0x%02x (tol 1)",
                  (unsigned)((r.pos / 4u) % RT_W), (unsigned)((r.pos / 4u) / RT_W), (unsigned)(r.pos % 4u), r.got,
                  r.want);
         ok = 0;
      } else if (cmp_bytes_tol(ad[2].data, ert, rt_bytes, 1, &r), !r.ok) {
         snprintf(det, sizeof(det), "rt dut vs expected px (%u,%u) ch %u: got 0x%02x want 0x%02x (tol 1)",
                  (unsigned)((r.pos / 4u) % RT_W), (unsigned)((r.pos / 4u) / RT_W), (unsigned)(r.pos % 4u), r.got,
                  r.want);
         ok = 0;
      }
   }
   if (ok) {
      test_pass("uavs_vs_ps", "VS u1 and PS u2 bitwise identical, rt within 1 per byte");
   } else {
      test_fail("uavs_vs_ps", det);
   }
   free_rbs(ad, 3);
   free_rbs(bd, 3);
}

/* uavs_vs_indirect：间接与同参数的直接绘制逐位相同；非索引计数恰为 60，带索引计数两侧各在 [6, 12] */
static void
t_f111_uavs_vs_indirect(pdev_t *dut, pdev_t *ref)
{
   rb_t ad[4], bd[4];
   char det[260];
   const size_t bytes = (size_t)F111_RAW_WORDS * sizeof(uint32_t);
   int ok = 1;

   /* 软件屏把有类型缓冲 UAV 的存储按资源格式 R8_UINT 落字节，计算着色器写的绘制参数不是 32 位字，
    * 读回的顶点数与实例数因此与两侧都按 32 位字写的期望不符。softpipe 不改，这一项记 SKIP。 */
   if (g_swdll != NULL) {
      test_skip("uavs_vs_indirect", "software screen stores typed buffer UAV by resource format, not view format");
      return;
   }
   if (!urun_both(dut, ref, "uavs_vs_indirect", work_f111_uavs_vs_indirect, ad, bd)) {
      return;
   }
   for (int i = 0; i < 4; i++) {
      if (ad[i].size != bytes || bd[i].size != bytes) {
         snprintf(det, sizeof(det), "output %d size dut=%llu ref=%llu, want %llu", i, (unsigned long long)ad[i].size,
                  (unsigned long long)bd[i].size, (unsigned long long)bytes);
         test_fail("uavs_vs_indirect", det);
         free_rbs(ad, 4);
         free_rbs(bd, 4);
         return;
      }
   }
   {
      const uint32_t *di0 = (const uint32_t *)ad[0].data, *di1 = (const uint32_t *)ad[1].data;
      const uint32_t *dd0 = (const uint32_t *)ad[2].data, *dd1 = (const uint32_t *)ad[3].data;
      const uint32_t *ri0 = (const uint32_t *)bd[0].data, *ri1 = (const uint32_t *)bd[1].data;
      const uint32_t *rd0 = (const uint32_t *)bd[2].data, *rd1 = (const uint32_t *)bd[3].data;
      if (di0[0] != 60u || dd0[0] != 60u || ri0[0] != 60u || rd0[0] != 60u) {
         snprintf(det, sizeof(det), "non-indexed count dut ind=%u dir=%u ref ind=%u dir=%u, want 60", di0[0], dd0[0],
                  ri0[0], rd0[0]);
         ok = 0;
      } else if (di1[0] < 6u || di1[0] > 12u || ri1[0] < 6u || ri1[0] > 12u) {
         snprintf(det, sizeof(det), "indexed count dut ind=%u ref ind=%u, want in [6, 12]", di1[0], ri1[0]);
         ok = 0;
      } else if (!f111_cmp_words(di0, dd0, F111_VS_VERTS, 1, "dut indirect vs direct non-indexed", det,
                                 sizeof(det))) {
         ok = 0;
      } else if (!f111_cmp_words(di1, dd1, 6u, 1, "dut indirect vs direct indexed", det, sizeof(det))) {
         ok = 0;
      } else if (!f111_cmp_words(ri0, rd0, F111_VS_VERTS, 1, "ref indirect vs direct non-indexed", det,
                                 sizeof(det))) {
         ok = 0;
      } else if (!f111_cmp_words(ri1, rd1, 6u, 1, "ref indirect vs direct indexed", det, sizeof(det))) {
         ok = 0;
      } else if (!f111_cmp_words(di0, ri0, F111_VS_VERTS, 1, "dut vs ref non-indexed value", det, sizeof(det))) {
         ok = 0;
      } else if (!f111_cmp_words(di1, ri1, 6u, 1, "dut vs ref indexed value", det, sizeof(det))) {
         ok = 0;
      }
   }
   if (ok) {
      test_pass("uavs_vs_indirect", "two indirect draws match the same-argument direct draws");
   } else {
      test_fail("uavs_vs_indirect", det);
   }
   free_rbs(ad, 4);
   free_rbs(bd, 4);
}

/* 定义在第二组的输出辅助里：失败时一次打出全部不对的槽号。 */
static void f111_print_wrong_slots(const char *item, const uint32_t *dut, const uint32_t *ref, const uint32_t *exp,
                                   uint32_t n);
static void f111_print_counter_slots(const rb_t *dut_app, const rb_t *ref_app, const uint32_t *dut_cnt,
                                     const uint32_t *ref_cnt, const uint32_t *exp);

/* uav64_cs：槽 i 的元素写成 i，两侧与期望值都逐位相同 */
static void
t_f111_uav64_cs(pdev_t *dut, pdev_t *ref)
{
   rb_t ad[4], bd[4];
   uint32_t exp[F111_SLOTS];
   char det[260];
   const size_t bytes = (size_t)F111_SLOTS * sizeof(uint32_t);
   int ok = 1;

   for (uint32_t i = 0; i < F111_SLOTS; i++) {
      exp[i] = i;
   }
   if (!urun_both(dut, ref, "uav64_cs", work_f111_uav64_cs, ad, bd)) {
      return;
   }
   if (ad[0].size != bytes || bd[0].size != bytes) {
      snprintf(det, sizeof(det), "size dut=%llu ref=%llu, want %llu", (unsigned long long)ad[0].size,
               (unsigned long long)bd[0].size, (unsigned long long)bytes);
      test_fail("uav64_cs", det);
      free_rbs(ad, 1);
      free_rbs(bd, 1);
      return;
   }
   {
      const uint32_t *d = (const uint32_t *)ad[0].data, *r = (const uint32_t *)bd[0].data;
      if (!f111_cmp_words(d, r, F111_SLOTS, 0, "dut vs ref", det, sizeof(det))) {
         ok = 0;
      } else if (!f111_words_expect(d, exp, F111_SLOTS, 0, "dut", det, sizeof(det))) {
         ok = 0;
      }
      if (!ok) {
         f111_print_wrong_slots("uav64_cs", d, r, exp, F111_SLOTS);
      }
   }
   if (ok) {
      test_pass("uav64_cs", "64 compute UAV slots each wrote its slot index");
   } else {
      test_fail("uav64_cs", det);
   }
   free_rbs(ad, 1);
   free_rbs(bd, 1);
}

/* uav64_om：u0 不绑，元素 0 停在哨兵；u1～u63 的元素写成槽号。两侧与期望值都逐位相同 */
static void
t_f111_uav64_om(pdev_t *dut, pdev_t *ref)
{
   rb_t ad[4], bd[4];
   uint32_t exp[F111_SLOTS];
   char det[260];
   const size_t bytes = (size_t)F111_SLOTS * sizeof(uint32_t);
   int ok = 1;

   for (uint32_t i = 0; i < F111_SLOTS; i++) {
      exp[i] = i == 0u ? 0xDEADBEEFu : i;
   }
   if (!urun_both(dut, ref, "uav64_om", work_f111_uav64_om, ad, bd)) {
      return;
   }
   if (ad[0].size != bytes || bd[0].size != bytes) {
      snprintf(det, sizeof(det), "size dut=%llu ref=%llu, want %llu", (unsigned long long)ad[0].size,
               (unsigned long long)bd[0].size, (unsigned long long)bytes);
      test_fail("uav64_om", det);
      free_rbs(ad, 1);
      free_rbs(bd, 1);
      return;
   }
   {
      const uint32_t *d = (const uint32_t *)ad[0].data, *r = (const uint32_t *)bd[0].data;
      if (!f111_cmp_words(d, r, F111_SLOTS, 0, "dut vs ref", det, sizeof(det))) {
         ok = 0;
      } else if (!f111_words_expect(d, exp, F111_SLOTS, 0, "dut", det, sizeof(det))) {
         ok = 0;
      }
      if (!ok) {
         f111_print_wrong_slots("uav64_om", d, r, exp, F111_SLOTS);
      }
   }
   if (ok) {
      test_pass("uav64_om", "PS wrote slots u1..u63 from one draw with one render target");
   } else {
      test_fail("uav64_om", det);
   }
   free_rbs(ad, 1);
   free_rbs(bd, 1);
}

/* uav64_counter：三个计数都是 64，第 4 个字仍是哨兵；三个追加缓冲的内容按多重集合比（追加的次序
 * 不定），并比对每个缓冲都是 0..63 */
static void
t_f111_uav64_counter(pdev_t *dut, pdev_t *ref)
{
   rb_t ad[4], bd[4];
   uint32_t exp[F111_SLOTS];
   char det[260];
   const size_t bytes = (size_t)F111_SLOTS * sizeof(uint32_t);
   const uint32_t *dc = NULL;
   int ok = 1;

   for (uint32_t i = 0; i < F111_SLOTS; i++) {
      exp[i] = i;
   }
   if (!urun_both(dut, ref, "uav64_counter", work_f111_uav64_counter, ad, bd)) {
      return;
   }
   for (int i = 0; i < 3; i++) {
      if (ad[i].size != bytes || bd[i].size != bytes) {
         snprintf(det, sizeof(det), "append %d size dut=%llu ref=%llu, want %llu", i,
                  (unsigned long long)ad[i].size, (unsigned long long)bd[i].size, (unsigned long long)bytes);
         test_fail("uav64_counter", det);
         free_rbs(ad, 4);
         free_rbs(bd, 4);
         return;
      }
   }
   if (ad[3].size != 16u || bd[3].size != 16u) {
      snprintf(det, sizeof(det), "counts size dut=%llu ref=%llu, want 16", (unsigned long long)ad[3].size,
               (unsigned long long)bd[3].size);
      test_fail("uav64_counter", det);
      free_rbs(ad, 4);
      free_rbs(bd, 4);
      return;
   }
   dc = (const uint32_t *)ad[3].data;
   for (int i = 0; i < 3; i++) {
      static const UINT slot_of[3] = { 0u, 40u, 63u };
      const UINT rc = ((const uint32_t *)bd[3].data)[i];
      if (dc[i] != 64u || rc != 64u) {
         snprintf(det, sizeof(det), "slot %u count dut=%u ref=%u, want 64", slot_of[i], dc[i], rc);
         ok = 0;
         break;
      }
   }
   if (ok && (dc[3] != 0x5A5A5A04u || ((const uint32_t *)bd[3].data)[3] != 0x5A5A5A04u)) {
      snprintf(det, sizeof(det), "counts sentinel dut=0x%08x ref=0x%08x, want 0x5a5a5a04", dc[3],
               ((const uint32_t *)bd[3].data)[3]);
      ok = 0;
   }
   for (int i = 0; ok && i < 3; i++) {
      cmp_t r;
      if (!cmp_set_u32((const uint32_t *)ad[i].data, (const uint32_t *)bd[i].data, F111_SLOTS, &r)) {
         snprintf(det, sizeof(det), "append %d multiset compare out of memory", i);
         ok = 0;
      } else if (!r.ok) {
         snprintf(det, sizeof(det), "append %d multiset element %zu: got 0x%08x want 0x%08x", i, r.pos, r.got,
                  r.want);
         ok = 0;
      } else if (!cmp_set_u32((const uint32_t *)ad[i].data, exp, F111_SLOTS, &r)) {
         snprintf(det, sizeof(det), "append %d expected compare out of memory", i);
         ok = 0;
      } else if (!r.ok) {
         snprintf(det, sizeof(det), "append %d expected element %zu: got 0x%08x want 0x%08x", i, r.pos, r.got, r.want);
         ok = 0;
      }
   }
   if (ok) {
      test_pass("uav64_counter", "counts u0/u40/u63 = 64 each, appended contents match as multisets");
   } else {
      f111_print_counter_slots(ad, bd, dc, (const uint32_t *)bd[3].data, exp);
      test_fail("uav64_counter", det);
   }
   free_rbs(ad, 4);
   free_rbs(bd, 4);
}

/* ---- 第二组：强制采样数、只绑 UAV 的绘制、ClearView ------------------------------------------------ */

/* 第二组的渲染目标与纹理都是 64x64；覆盖位的负载画两块斜边斜率不同的三角形 */
#define F111_G2_W 64u
#define F111_G2_H 64u
/* uavonly_fsc 的补丁：视口偏移 4000 与 8x8 的边长。补丁要落在 64x64 纹理的左上角，因此像素着色器
 * 减去偏移后取纹素；偏移大于任何纹理边长，帧缓冲按 64x64 截断时这块补丁不会被着色，读回停在清除值。 */
#define F111_G2_PATCH_OFF 4000u
#define F111_G2_PATCH_W 8u

/* 当前负载用的强制采样数：负载函数只收 pdev_t，与 g_fmt_rt_cur 同一做法（探针单线程） */
static UINT g_f111_fsc_cur;

/* 带采样子数的 2D 纹理：多重采样目标不能用初值，先建后清 */
static ID3D11Texture2D *
f111_mk_tex_ms(pdev_t *d, DXGI_FORMAT fmt, UINT w, UINT h, UINT array, UINT samples, UINT bind, HRESULT *err)
{
   D3D11_TEXTURE2D_DESC td;
   memset(&td, 0, sizeof(td));
   td.Width = w;
   td.Height = h;
   td.MipLevels = 1;
   td.ArraySize = array;
   td.Format = fmt;
   td.SampleDesc.Count = samples;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = bind;
   ID3D11Texture2D *tex = NULL;
   *err = d->dev->lpVtbl->CreateTexture2D(d->dev, &td, NULL, &tex);
   if (FAILED(*err)) {
      return NULL;
   }
   return tex;
}

/* 带强制采样数的光栅状态：不剔除（两块三角形的绕序不进判据）、深度裁剪开。强制采样数只在
 * D3D11.1 的光栅状态描述里，因此走 ID3D11Device1 的 CreateRasterizerState1。 */
static int
f111_mk_rs_fsc(pdev_t *d, UINT fsc, ID3D11RasterizerState **prs, HRESULT *err)
{
   D3D11_RASTERIZER_DESC1 rd;
   ID3D11Device1 *dev1 = NULL;
   ID3D11RasterizerState1 *rs1 = NULL;
   memset(&rd, 0, sizeof(rd));
   rd.FillMode = D3D11_FILL_SOLID;
   rd.CullMode = D3D11_CULL_NONE;
   rd.DepthClipEnable = TRUE;
   rd.ForcedSampleCount = fsc;
   *err = d->dev->lpVtbl->QueryInterface(d->dev, &IID_ID3D11Device1, (void **)&dev1);
   if (FAILED(*err) || !dev1) {
      return 0;
   }
   *err = dev1->lpVtbl->CreateRasterizerState1(dev1, &rd, &rs1);
   dev1->lpVtbl->Release(dev1);
   if (FAILED(*err) || !rs1) {
      return 0;
   }
   /* ID3D11RasterizerState1 以 ID3D11RasterizerState 为基接口，绑定时用基接口即可 */
   *prs = (ID3D11RasterizerState *)rs1;
   return 1;
}

/* 试建一次某个取值的组合再放掉：组合建不出时据此记 SKIP（参照侧）或 FAIL（被测侧） */
static int
f111_try_rs_fsc(pdev_t *d, UINT fsc, HRESULT *err)
{
   ID3D11RasterizerState *rs = NULL;
   if (!f111_mk_rs_fsc(d, fsc, &rs, err)) {
      return 0;
   }
   rs->lpVtbl->Release(rs);
   return 1;
}

/* 两边能不能建这个强制采样数。返回 1 都能建；0 参照侧不能；-1 被测侧不能。不打判据行，
 * 原因写进 det，由调用方决定这一档是整项的结论还是失败时的附加行。 */
static int
f111_check_fsc(pdev_t *dut, pdev_t *ref, UINT fsc, char *det, size_t detn)
{
   HRESULT hr = S_OK;
   if (!f111_try_rs_fsc(ref, fsc, &hr)) {
      snprintf(det, detn, "ref cannot create a rasterizer state with ForcedSampleCount=%u, hr=0x%08lx", fsc,
               (unsigned long)hr);
      return 0;
   }
   hr = S_OK;
   if (!f111_try_rs_fsc(dut, fsc, &hr)) {
      snprintf(det, detn, "dut cannot create a rasterizer state with ForcedSampleCount=%u, hr=0x%08lx", fsc,
               (unsigned long)hr);
      return -1;
   }
   return 1;
}

/* 层级门：参照侧建不出该组合时整项 SKIP，被测侧建不出时 FAIL。返回 1 表示两边都能建 */
static int
f111_gate_fsc(const char *name, pdev_t *dut, pdev_t *ref, UINT fsc, char *det, size_t detn)
{
   const int code = f111_check_fsc(dut, ref, fsc, det, detn);
   if (code == 0) {
      test_skip(name, det);
      return 0;
   }
   if (code < 0) {
      test_fail(name, det);
      return 0;
   }
   return 1;
}

/* 当前负载的两块三角形，按 (x0,y0,x1,y1,x2,y2) 三个顶点一组。与 HLSL_F111_VS_TRI 的坐标必须相同：
 * 期望值（fsc1_msaa 的逐像素判定）与着色器用同一组数。 */
static const float g_f111_tri[2][6] = {
   { -1.0f, -1.0f, 0.8f, -1.0f, -1.0f, 0.6f },
   { 1.0f, 1.0f, -0.5f, 1.0f, 1.0f, -0.8f },
};

/* 点是否在三角形内：三条边的叉积同号。顶点在 NDC，y 向上。 */
static int
f111_point_in_tri(float px, float py, const float *t)
{
   float c0 = (t[2] - t[0]) * (py - t[1]) - (t[3] - t[1]) * (px - t[0]);
   float c1 = (t[4] - t[2]) * (py - t[3]) - (t[5] - t[3]) * (px - t[2]);
   float c2 = (t[0] - t[4]) * (py - t[5]) - (t[1] - t[5]) * (px - t[4]);
   return (c0 >= 0.0f && c1 >= 0.0f && c2 >= 0.0f) || (c0 <= 0.0f && c1 <= 0.0f && c2 <= 0.0f);
}

/* 像素中心的 NDC 坐标：视口 64x64 铺满 [-1,1]，像素 (x,y) 的中心是 (x+0.5, y+0.5) */
static void
f111_pixel_center(uint32_t x, uint32_t y, float *px, float *py)
{
   *px = (float)((double)x + 0.5) * 2.0f / (float)F111_G2_W - 1.0f;
   *py = 1.0f - (float)((double)y + 0.5) * 2.0f / (float)F111_G2_H;
}

/* tir_cov：单采样 R32_UINT 渲染目标，像素着色器写 countbits(SV_Coverage)，画两块斜边斜率不同的
 * 三角形。输出是 64x64 的 uint 纹理。 */
static int
work_f111_tir_cov(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   ID3D11Texture2D *rt = NULL;
   ID3D11RenderTargetView *rtv = NULL;
   ID3D11RasterizerState *rs = NULL;
   ID3D11VertexShader *vs = NULL;
   ID3D11PixelShader *ps = NULL;

   rt = mk_tex2d(d, DXGI_FORMAT_R32_UINT, F111_G2_W, F111_G2_H, 1, D3D11_BIND_RENDER_TARGET, NULL, err);
   if (!rt) {
      goto fail;
   }
   *err = d->dev->lpVtbl->CreateRenderTargetView(d->dev, (ID3D11Resource *)rt, NULL, &rtv);
   if (FAILED(*err) || !rtv) {
      goto fail;
   }
   if (!f111_mk_rs_fsc(d, g_f111_fsc_cur, &rs, err)) {
      goto fail;
   }
   vs = mk_vs(d, g_f111_vs_tri, err);
   if (!vs) {
      goto fail;
   }
   ps = mk_ps(d, g_f111_ps_cov, NULL, err);
   if (!ps) {
      goto fail;
   }
   {
      const float zero[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
      const D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)F111_G2_W, (float)F111_G2_H, 0.0f, 1.0f };
      d->ctx->lpVtbl->ClearRenderTargetView(d->ctx, rtv, zero);
      d->ctx->lpVtbl->OMSetRenderTargets(d->ctx, 1, &rtv, NULL);
      d->ctx->lpVtbl->OMSetBlendState(d->ctx, NULL, NULL, 0xFFFFFFFFu);
      d->ctx->lpVtbl->RSSetState(d->ctx, rs);
      d->ctx->lpVtbl->RSSetViewports(d->ctx, 1, &vp);
      d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      d->ctx->lpVtbl->IASetInputLayout(d->ctx, NULL);
      d->ctx->lpVtbl->VSSetShader(d->ctx, vs, NULL, 0);
      d->ctx->lpVtbl->PSSetShader(d->ctx, ps, NULL, 0);
      d->ctx->lpVtbl->Draw(d->ctx, 6, 0);
   }
   f111_draw_end(d, rs, 0);
   rs = NULL;
   ps->lpVtbl->Release(ps);
   vs->lpVtbl->Release(vs);
   rtv->lpVtbl->Release(rtv);
   out->res[0] = (ID3D11Resource *)rt;
   out->kind[0] = 2;
   out->bpp[0] = 4;
   out->n = 1;
   return 1;
fail:
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   if (rs) {
      rs->lpVtbl->Release(rs);
   }
   if (rtv) {
      rtv->lpVtbl->Release(rtv);
   }
   if (rt) {
      rt->lpVtbl->Release(rt);
   }
   return 0;
}

/* uavonly_fsc：不绑渲染目标与深度模板，只把覆盖位数原子加进 RWTexture2D<uint>。主图用两块三角形
 * （视口 64x64），再在视口偏移 (4000,4000) 画一个盖满 8x8 的三角形，像素着色器减去偏移后写回
 * 左上角。两个纹理都先清成 0。 */
static int
work_f111_uavonly_fsc(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   ID3D11Texture2D *tmain = NULL, *tpatch = NULL;
   ID3D11UnorderedAccessView *umain = NULL, *upatch = NULL;
   ID3D11VertexShader *vs = NULL, *vs_id = NULL;
   ID3D11PixelShader *ps = NULL, *ps_patch = NULL;
   ID3D11RasterizerState *rs = NULL;

   tmain = mk_tex2d(d, DXGI_FORMAT_R32_UINT, F111_G2_W, F111_G2_H, 1, D3D11_BIND_UNORDERED_ACCESS, NULL, err);
   if (!tmain) {
      goto fail;
   }
   tpatch = mk_tex2d(d, DXGI_FORMAT_R32_UINT, F111_G2_W, F111_G2_H, 1, D3D11_BIND_UNORDERED_ACCESS, NULL, err);
   if (!tpatch) {
      goto fail;
   }
   umain = mk_uav_tex2d(d, tmain, err);
   if (!umain) {
      goto fail;
   }
   upatch = mk_uav_tex2d(d, tpatch, err);
   if (!upatch) {
      goto fail;
   }
   vs = mk_vs(d, g_f111_vs_tri, err);
   if (!vs) {
      goto fail;
   }
   vs_id = mk_vs(d, g_f111_vs_id, err);
   if (!vs_id) {
      goto fail;
   }
   ps = mk_ps(d, g_f111_ps_covonly, NULL, err);
   if (!ps) {
      goto fail;
   }
   ps_patch = mk_ps(d, g_f111_ps_patch, NULL, err);
   if (!ps_patch) {
      goto fail;
   }
   if (!f111_mk_rs_fsc(d, g_f111_fsc_cur, &rs, err)) {
      goto fail;
   }
   {
      const UINT zero[4] = { 0u, 0u, 0u, 0u };
      const D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)F111_G2_W, (float)F111_G2_H, 0.0f, 1.0f };
      const D3D11_VIEWPORT vp_patch = { (float)F111_G2_PATCH_OFF, (float)F111_G2_PATCH_OFF,
                                        (float)F111_G2_PATCH_W, (float)F111_G2_PATCH_W, 0.0f, 1.0f };
      d->ctx->lpVtbl->ClearUnorderedAccessViewUint(d->ctx, umain, zero);
      d->ctx->lpVtbl->ClearUnorderedAccessViewUint(d->ctx, upatch, zero);
      d->ctx->lpVtbl->RSSetState(d->ctx, rs);
      d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      d->ctx->lpVtbl->IASetInputLayout(d->ctx, NULL);
      d->ctx->lpVtbl->GSSetShader(d->ctx, NULL, NULL, 0);
      /* 主图：0 个渲染目标、1 个 UAV、没有深度模板视图 */
      d->ctx->lpVtbl->RSSetViewports(d->ctx, 1, &vp);
      d->ctx->lpVtbl->VSSetShader(d->ctx, vs, NULL, 0);
      d->ctx->lpVtbl->PSSetShader(d->ctx, ps, NULL, 0);
      d->ctx->lpVtbl->OMSetRenderTargetsAndUnorderedAccessViews(d->ctx, 0, NULL, NULL, 0, 1, &umain, NULL);
      d->ctx->lpVtbl->Draw(d->ctx, 6, 0);
      /* 补丁：视口偏移 4000，盖满 8x8 的三角形把覆盖位数写回纹理左上角 */
      d->ctx->lpVtbl->RSSetViewports(d->ctx, 1, &vp_patch);
      d->ctx->lpVtbl->VSSetShader(d->ctx, vs_id, NULL, 0);
      d->ctx->lpVtbl->PSSetShader(d->ctx, ps_patch, NULL, 0);
      d->ctx->lpVtbl->OMSetRenderTargetsAndUnorderedAccessViews(d->ctx, 0, NULL, NULL, 0, 1, &upatch, NULL);
      d->ctx->lpVtbl->Draw(d->ctx, 3, 0);
   }
   f111_draw_end(d, rs, 1);
   rs = NULL;
   ps_patch->lpVtbl->Release(ps_patch);
   ps->lpVtbl->Release(ps);
   vs_id->lpVtbl->Release(vs_id);
   vs->lpVtbl->Release(vs);
   upatch->lpVtbl->Release(upatch);
   umain->lpVtbl->Release(umain);
   out->res[0] = (ID3D11Resource *)tmain;
   out->kind[0] = 2;
   out->bpp[0] = 4;
   out->res[1] = (ID3D11Resource *)tpatch;
   out->kind[1] = 2;
   out->bpp[1] = 4;
   out->n = 2;
   return 1;
fail:
   if (ps_patch) {
      ps_patch->lpVtbl->Release(ps_patch);
   }
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (vs_id) {
      vs_id->lpVtbl->Release(vs_id);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   if (rs) {
      rs->lpVtbl->Release(rs);
   }
   if (upatch) {
      upatch->lpVtbl->Release(upatch);
   }
   if (umain) {
      umain->lpVtbl->Release(umain);
   }
   if (tpatch) {
      tpatch->lpVtbl->Release(tpatch);
   }
   if (tmain) {
      tmain->lpVtbl->Release(tmain);
   }
   return 0;
}

/* fsc1_msaa：4 倍多重采样的 R8G8B8A8_UNORM 目标、强制采样数 1。光栅化按像素中心判定，像素着色器
 * 的结果写到全部 4 个采样，解析到单采样目标后读回。 */
static int
work_f111_fsc1_msaa(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   static const float clear[4] = { 0.125f, 0.375f, 0.625f, 1.0f };
   ID3D11Texture2D *msaa = NULL, *res = NULL;
   ID3D11RenderTargetView *rtv = NULL;
   ID3D11RasterizerState *rs = NULL;
   ID3D11VertexShader *vs = NULL;
   ID3D11PixelShader *ps = NULL;

   msaa = f111_mk_tex_ms(d, DXGI_FORMAT_R8G8B8A8_UNORM, F111_G2_W, F111_G2_H, 1, 4, D3D11_BIND_RENDER_TARGET, err);
   if (!msaa) {
      goto fail;
   }
   res = mk_tex2d(d, DXGI_FORMAT_R8G8B8A8_UNORM, F111_G2_W, F111_G2_H, 1, 0, NULL, err);
   if (!res) {
      goto fail;
   }
   *err = d->dev->lpVtbl->CreateRenderTargetView(d->dev, (ID3D11Resource *)msaa, NULL, &rtv);
   if (FAILED(*err) || !rtv) {
      goto fail;
   }
   if (!f111_mk_rs_fsc(d, 1, &rs, err)) {
      goto fail;
   }
   vs = mk_vs(d, g_f111_vs_tri, err);
   if (!vs) {
      goto fail;
   }
   ps = mk_ps(d, g_f111_ps_const, NULL, err);
   if (!ps) {
      goto fail;
   }
   {
      const D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)F111_G2_W, (float)F111_G2_H, 0.0f, 1.0f };
      d->ctx->lpVtbl->ClearRenderTargetView(d->ctx, rtv, clear);
      d->ctx->lpVtbl->OMSetRenderTargets(d->ctx, 1, &rtv, NULL);
      d->ctx->lpVtbl->OMSetBlendState(d->ctx, NULL, NULL, 0xFFFFFFFFu);
      d->ctx->lpVtbl->RSSetState(d->ctx, rs);
      d->ctx->lpVtbl->RSSetViewports(d->ctx, 1, &vp);
      d->ctx->lpVtbl->IASetPrimitiveTopology(d->ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      d->ctx->lpVtbl->IASetInputLayout(d->ctx, NULL);
      d->ctx->lpVtbl->VSSetShader(d->ctx, vs, NULL, 0);
      d->ctx->lpVtbl->PSSetShader(d->ctx, ps, NULL, 0);
      d->ctx->lpVtbl->Draw(d->ctx, 6, 0);
      d->ctx->lpVtbl->ResolveSubresource(d->ctx, (ID3D11Resource *)res, 0, (ID3D11Resource *)msaa, 0,
                                         DXGI_FORMAT_R8G8B8A8_UNORM);
   }
   f111_draw_end(d, rs, 0);
   rs = NULL;
   ps->lpVtbl->Release(ps);
   vs->lpVtbl->Release(vs);
   rtv->lpVtbl->Release(rtv);
   msaa->lpVtbl->Release(msaa);
   out->res[0] = (ID3D11Resource *)res;
   out->kind[0] = 2;
   out->bpp[0] = 4;
   out->n = 1;
   return 1;
fail:
   if (ps) {
      ps->lpVtbl->Release(ps);
   }
   if (vs) {
      vs->lpVtbl->Release(vs);
   }
   if (rs) {
      rs->lpVtbl->Release(rs);
   }
   if (rtv) {
      rtv->lpVtbl->Release(rtv);
   }
   if (res) {
      res->lpVtbl->Release(res);
   }
   if (msaa) {
      msaa->lpVtbl->Release(msaa);
   }
   return 0;
}

/* clearview 是否连深度矩形一起比：被测设备报 ClearViewAlsoSupportsDepthOnlyFormats 为 0 时，运行时不把
 * 只含深度的 ClearView 送进驱动，深度矩形停在调用前的值，两侧都不发这一条，也不比它。
 * 负载函数只收 pdev_t，与 g_f111_fsc_cur 同一做法（探针单线程）。 */
static BOOL g_f111_cv_depth = TRUE;

/* clearview 的资源：R32_UINT 纹理（两个矩形）、R8G8B8A8_UNORM 二维数组（2 层，一个矩形）、
 * R32_UINT 缓冲（矩形按元素范围），纹理与缓冲先填哨兵；ClearView 只改矩形内的部分。
 * g_f111_cv_depth 为 TRUE 时另加第四份 D32_FLOAT 深度模板（一个矩形），先清成 0.25；为 FALSE 时
 * 不建这份资源，读回三份。 */
static int
work_f111_clearview(pdev_t *d, uwork_out_t *out, HRESULT *err)
{
   static uint32_t u32_init[F111_G2_W * F111_G2_H];
   static uint32_t buf_init[32];
   static uint8_t arr_init[2u * F111_G2_W * F111_G2_H * 4u];
   ID3D11Texture2D *tu32 = NULL, *tarr = NULL, *tdepth = NULL;
   ID3D11Buffer *buf = NULL;
   ID3D11UnorderedAccessView *uav_u32 = NULL, *uav_arr = NULL, *uav_buf = NULL;
   ID3D11DepthStencilView *dsv = NULL;
   ID3D11DeviceContext1 *ctx1 = NULL;
   float nan_value;
   const uint32_t nan_bits = 0x7FC00000u;

   for (uint32_t i = 0; i < F111_G2_W * F111_G2_H; i++) {
      u32_init[i] = 0xAAAAAAAAu;
   }
   for (uint32_t i = 0; i < 32u; i++) {
      buf_init[i] = 0x11111111u;
   }
   memset(arr_init, 0x5A, sizeof(arr_init));
   memcpy(&nan_value, &nan_bits, sizeof(nan_value));

   tu32 = mk_tex2d(d, DXGI_FORMAT_R32_UINT, F111_G2_W, F111_G2_H, 1, D3D11_BIND_UNORDERED_ACCESS, u32_init, err);
   if (!tu32) {
      goto fail;
   }
   tarr = mk_tex2d(d, DXGI_FORMAT_R8G8B8A8_UNORM, F111_G2_W, F111_G2_H, 2, D3D11_BIND_UNORDERED_ACCESS, arr_init,
                   err);
   if (!tarr) {
      goto fail;
   }
   buf = mk_buffer(d, 32u * 4u, D3D11_BIND_UNORDERED_ACCESS, 0, 0, buf_init, err);
   if (!buf) {
      goto fail;
   }
   uav_u32 = mk_uav_tex2d(d, tu32, err);
   if (!uav_u32) {
      goto fail;
   }
   uav_arr = mk_uav_tex2darr(d, tarr, err);
   if (!uav_arr) {
      goto fail;
   }
   uav_buf = mk_uav_buf(d, buf, DXGI_FORMAT_R32_UINT, 0, 32, err);
   if (!uav_buf) {
      goto fail;
   }
   if (g_f111_cv_depth) {
      tdepth = mk_tex2d(d, DXGI_FORMAT_D32_FLOAT, F111_G2_W, F111_G2_H, 1, D3D11_BIND_DEPTH_STENCIL, NULL, err);
      if (!tdepth) {
         goto fail;
      }
      *err = d->dev->lpVtbl->CreateDepthStencilView(d->dev, (ID3D11Resource *)tdepth, NULL, &dsv);
      if (FAILED(*err) || !dsv) {
         goto fail;
      }
   }
   *err = d->ctx->lpVtbl->QueryInterface(d->ctx, &IID_ID3D11DeviceContext1, (void **)&ctx1);
   if (FAILED(*err) || !ctx1) {
      goto fail;
   }
   {
      const float c_u32[4] = { 235.7f, -1.0f, nan_value, 1e10f };
      const float c_arr[4] = { 0.25f, 0.4f, 0.6f, 1.0f };
      const float c_buf[4] = { 7.0f, 0.0f, 0.0f, 0.0f };
      const float c_depth[4] = { 0.5f, 0.0f, 0.0f, 0.0f };
      const D3D11_RECT r_u32[2] = { { 1, 1, 4, 4 }, { 5, 2, 8, 7 } };
      const D3D11_RECT r_arr = { 2, 2, 6, 6 };
      const D3D11_RECT r_buf = { 4, 0, 12, 1 };
      const D3D11_RECT r_depth = { 2, 2, 6, 6 };
      ctx1->lpVtbl->ClearView(ctx1, (ID3D11View *)uav_u32, c_u32, r_u32, 2);
      ctx1->lpVtbl->ClearView(ctx1, (ID3D11View *)uav_arr, c_arr, &r_arr, 1);
      ctx1->lpVtbl->ClearView(ctx1, (ID3D11View *)uav_buf, c_buf, &r_buf, 1);
      /* 深度矩形只在被测设备报 ClearViewAlsoSupportsDepthOnlyFormats 时发：为 0 时运行时不把只含深度的
       * ClearView 送进驱动，深度停在调用前的值，两侧都不发这一条，避免"两边都没清"被当成相同。 */
      if (g_f111_cv_depth) {
         d->ctx->lpVtbl->ClearDepthStencilView(d->ctx, dsv, D3D11_CLEAR_DEPTH, 0.25f, 0);
         ctx1->lpVtbl->ClearView(ctx1, (ID3D11View *)dsv, c_depth, &r_depth, 1);
      }
   }
   ctx1->lpVtbl->Release(ctx1);
   if (dsv) {
      dsv->lpVtbl->Release(dsv);
   }
   uav_buf->lpVtbl->Release(uav_buf);
   uav_arr->lpVtbl->Release(uav_arr);
   uav_u32->lpVtbl->Release(uav_u32);
   out->res[0] = (ID3D11Resource *)tu32;
   out->kind[0] = 2;
   out->bpp[0] = 4;
   out->res[1] = (ID3D11Resource *)tarr;
   out->kind[1] = 2;
   out->bpp[1] = 4;
   out->res[2] = (ID3D11Resource *)buf;
   out->kind[2] = 0;
   if (g_f111_cv_depth) {
      out->res[3] = (ID3D11Resource *)tdepth;
      out->kind[3] = 2;
      out->bpp[3] = 4;
      out->n = 4;
   } else {
      out->n = 3;
   }
   return 1;
fail:
   if (ctx1) {
      ctx1->lpVtbl->Release(ctx1);
   }
   if (dsv) {
      dsv->lpVtbl->Release(dsv);
   }
   if (uav_buf) {
      uav_buf->lpVtbl->Release(uav_buf);
   }
   if (uav_arr) {
      uav_arr->lpVtbl->Release(uav_arr);
   }
   if (uav_u32) {
      uav_u32->lpVtbl->Release(uav_u32);
   }
   if (tdepth) {
      tdepth->lpVtbl->Release(tdepth);
   }
   if (buf) {
      buf->lpVtbl->Release(buf);
   }
   if (tarr) {
      tarr->lpVtbl->Release(tarr);
   }
   if (tu32) {
      tu32->lpVtbl->Release(tu32);
   }
   return 0;
}

/* ---- 第二组的判据项 ---------------------------------------------------------------------------------- */

/* 一侧的 64x64 uint 图里置位的最大值：最内侧的像素应被三角形的全部采样盖住，最大值等于强制采样数。
 * 两侧都报 1（或不报覆盖位）时据此判 FAIL，避免"两边都没写"被当成相同。 */
static uint32_t
f111_max_word(const rb_t *rb)
{
   const uint32_t *p = (const uint32_t *)rb->data;
   uint32_t m = 0;
   for (size_t i = 0; i < rb->size / sizeof(uint32_t); i++) {
      if (p[i] > m) {
         m = p[i];
      }
   }
   return m;
}

/* 一侧的视频里非零纹素的个数：0 表示这一侧什么都没画 */
static size_t
f111_nonzero_words(const rb_t *rb)
{
   const uint32_t *p = (const uint32_t *)rb->data;
   size_t n = 0;
   for (size_t i = 0; i < rb->size / sizeof(uint32_t); i++) {
      if (p[i] != 0u) {
         n++;
      }
   }
   return n;
}

/* 覆盖位数的直方图：0～16 各一格，更大的值并进 other。失败时按出现过的值打像素数。 */
#define F111_COV_BUCKETS 17

static void
f111_cov_tally(const uint32_t *p, size_t n, uint32_t hist[F111_COV_BUCKETS], size_t *other)
{
   memset(hist, 0, sizeof(uint32_t) * F111_COV_BUCKETS);
   *other = 0;
   for (size_t i = 0; i < n; i++) {
      if (p[i] < F111_COV_BUCKETS) {
         hist[p[i]]++;
      } else {
         (*other)++;
      }
   }
}

static void
f111_fmt_hist(char *buf, size_t n, const uint32_t hist[F111_COV_BUCKETS], size_t other)
{
   size_t used = 0;
   int any = 0;
   buf[0] = '\0';
   for (unsigned v = 0; v < F111_COV_BUCKETS; v++) {
      int wr;
      if (hist[v] == 0u) {
         continue;
      }
      if (used >= n) {
         return;
      }
      wr = snprintf(buf + used, n - used, "%s%u=%u", any ? " " : "", v, hist[v]);
      if (wr < 0 || (size_t)wr >= n - used) {
         return;
      }
      used += (size_t)wr;
      any = 1;
   }
   if (other != 0 && used < n) {
      snprintf(buf + used, n - used, "%sother=%zu", any ? " " : "", other);
      any = 1;
   }
   if (!any) {
      snprintf(buf, n, "none");
   }
}

/* 一档强制采样数的读回。have=1 时直方图有效；noted=1 时 note 是这一档没比成的原因。 */
typedef struct {
   UINT fsc;
   int have;
   int two; /* 1：uavonly 还有补丁图 */
   int noted;
   char note[260];
   size_t differ;
   size_t differ2;
   uint32_t dh[F111_COV_BUCKETS];
   uint32_t rh[F111_COV_BUCKETS];
   uint32_t dh2[F111_COV_BUCKETS];
   uint32_t rh2[F111_COV_BUCKETS];
   size_t doh, roh, doh2, roh2;
} f111_fsc_stat;

static void
f111_note_stat(f111_fsc_stat *st, const char *text)
{
   snprintf(st->note, sizeof(st->note), "%s", text);
   st->noted = 1;
}

/* 第一次失败的细节留下，后面的档不再改判据行。verdict：0 尚未失败，1 FAIL，2 SKIP。 */
static void
f111_keep_first(int *verdict, char *first, size_t firstn, int kind, const char *text)
{
   if (*verdict != 0) {
      return;
   }
   snprintf(first, firstn, "%s", text);
   *verdict = kind;
}

static void
f111_print_cov_lines(const char *item, const f111_fsc_stat *st, int n)
{
   const unsigned npx = F111_G2_W * F111_G2_H;
   for (int i = 0; i < n; i++) {
      if (st[i].have) {
         char dh[180], rh[180], dh2[180], rh2[180];
         f111_fmt_hist(dh, sizeof(dh), st[i].dh, st[i].doh);
         f111_fmt_hist(rh, sizeof(rh), st[i].rh, st[i].roh);
         if (st[i].two) {
            f111_fmt_hist(dh2, sizeof(dh2), st[i].dh2, st[i].doh2);
            f111_fmt_hist(rh2, sizeof(rh2), st[i].rh2, st[i].roh2);
            printf("    %s fsc %u: main differ %zu/%u dut %s ref %s; patch differ %zu/%u dut %s ref %s\n", item,
                   st[i].fsc, st[i].differ, npx, dh, rh, st[i].differ2, npx, dh2, rh2);
         } else {
            printf("    %s fsc %ux: differ %zu/%u; dut %s; ref %s\n", item, st[i].fsc, st[i].differ, npx, dh, rh);
         }
      } else if (st[i].noted) {
         printf("    %s fsc %u: %s\n", item, st[i].fsc, st[i].note);
      }
   }
   fflush(stdout);
}

/* 与参照或期望值不同的槽号一次打完。只打槽号，不改判据行里的第一处差异。 */
static void
f111_print_wrong_slots(const char *item, const uint32_t *dut, const uint32_t *ref, const uint32_t *exp, uint32_t n)
{
   char line[1024];
   size_t used = 0;
   int any = 0;
   int wr = snprintf(line, sizeof(line), "    %s wrong slots:", item);
   if (wr < 0) {
      return;
   }
   used = (size_t)wr;
   for (uint32_t i = 0; i < n; i++) {
      const int bad = (dut[i] != ref[i]) || (exp != NULL && dut[i] != exp[i]);
      if (!bad) {
         continue;
      }
      any = 1;
      if (used + 12 >= sizeof(line)) {
         break;
      }
      wr = snprintf(line + used, sizeof(line) - used, " %u", i);
      if (wr < 0) {
         return;
      }
      used += (size_t)wr;
   }
   if (any) {
      printf("%s\n", line);
      fflush(stdout);
   }
}

/* u0、u40、u63 里计数或追加内容不对的槽。哨兵字不是槽，不进这行。 */
static void
f111_print_counter_slots(const rb_t *dut_app, const rb_t *ref_app, const uint32_t *dut_cnt, const uint32_t *ref_cnt,
                         const uint32_t *exp)
{
   static const UINT slot_of[3] = { 0u, 40u, 63u };
   char line[160];
   size_t used = 0;
   int any = 0;
   int wr = snprintf(line, sizeof(line), "    uav64_counter wrong slots:");
   if (wr < 0 || dut_cnt == NULL || ref_cnt == NULL) {
      return;
   }
   used = (size_t)wr;
   for (int i = 0; i < 3; i++) {
      int bad = dut_cnt[i] != 64u || ref_cnt[i] != 64u;
      if (!bad) {
         cmp_t r;
         if (!cmp_set_u32((const uint32_t *)dut_app[i].data, (const uint32_t *)ref_app[i].data, F111_SLOTS, &r) ||
             !r.ok) {
            bad = 1;
         } else if (!cmp_set_u32((const uint32_t *)dut_app[i].data, exp, F111_SLOTS, &r) || !r.ok) {
            bad = 1;
         }
      }
      if (!bad) {
         continue;
      }
      any = 1;
      if (used + 8 >= sizeof(line)) {
         break;
      }
      wr = snprintf(line + used, sizeof(line) - used, " %u", slot_of[i]);
      if (wr < 0) {
         return;
      }
      used += (size_t)wr;
   }
   if (any) {
      printf("%s\n", line);
      fflush(stdout);
   }
}

/* 不同像素的个数，以及前 4 个像素两侧的 RGBA。side / tag 是两侧的名字（dut、ref 或 expected）。 */
static void
f111_print_rgba_diffs(const char *side, const uint8_t *side_px, const char *tag, const uint8_t *other)
{
   const size_t npx = (size_t)F111_G2_W * F111_G2_H;
   size_t shown_at[4];
   size_t ndiff = 0;
   int shown = 0;
   for (size_t i = 0; i < npx; i++) {
      const uint8_t *a = side_px + i * 4u;
      const uint8_t *b = other + i * 4u;
      if (a[0] == b[0] && a[1] == b[1] && a[2] == b[2] && a[3] == b[3]) {
         continue;
      }
      if (shown < 4) {
         shown_at[shown++] = i;
      }
      ndiff++;
   }
   printf("    fsc1_msaa: %zu of %zu pixels differ\n", ndiff, npx);
   for (int k = 0; k < shown; k++) {
      const size_t i = shown_at[k];
      const uint8_t *a = side_px + i * 4u;
      const uint8_t *b = other + i * 4u;
      printf("    fsc1_msaa px %zu (x=%zu y=%zu): %s rgba 0x%02x 0x%02x 0x%02x 0x%02x %s rgba 0x%02x 0x%02x 0x%02x 0x%02x\n",
             i, i % F111_G2_W, i / F111_G2_W, side, a[0], a[1], a[2], a[3], tag, b[0], b[1], b[2], b[3]);
   }
   fflush(stdout);
}

/* tir_cov：4、8、16 三次的覆盖位数逐像素相同，且每一侧的最大值等于该取值（最内侧的像素被全部采样
 * 覆盖）。2 只运行一次并打印两侧不同的像素数，不进判据。失败时每一档另打一行：不同的像素数，以及两侧
 * 每种覆盖位数各有多少像素。 */
static void
t_f111_tir_cov(pdev_t *dut, pdev_t *ref)
{
   static const UINT values[3] = { 4u, 8u, 16u };
   const D3D_FEATURE_LEVEL dl = dut->dev->lpVtbl->GetFeatureLevel(dut->dev);
   const D3D_FEATURE_LEVEL rl = ref->dev->lpVtbl->GetFeatureLevel(ref->dev);
   const size_t bytes = (size_t)F111_G2_W * F111_G2_H * sizeof(uint32_t);
   char det[260];
   char d[16], r[16];

   if (dl < D3D_FEATURE_LEVEL_11_1 || rl < D3D_FEATURE_LEVEL_11_1) {
      fl_str(dl, d, sizeof(d));
      fl_str(rl, r, sizeof(r));
      snprintf(det, sizeof(det), "dut fl=%s ref fl=%s: target-independent rasterization needs 11_1 on both sides", d, r);
      printf("NOTE: tir_cov is SKIP: %s\n", det);
      fflush(stdout);
      test_skip("tir_cov", det);
      return;
   }
   /* 软件屏没有 panfrost 的强制采样入口，大于 1 的取值在建光栅状态时被拒绝。
    * 本项的 4、8、16 与只打印的 2 都大于 1，整项记 SKIP，原因与前端的拒绝规则一致。 */
   if (g_swdll != NULL) {
      test_skip("tir_cov", "software screen rejects ForcedSampleCount > 1");
      return;
   }
   {
      f111_fsc_stat st[3];
      char first_det[260];
      int verdict = 0;
      memset(st, 0, sizeof(st));
      first_det[0] = '\0';
      for (int i = 0; i < 3; i++) {
         const UINT fsc = values[i];
         rb_t ad[4], bd[4];
         int gate;
         st[i].fsc = fsc;
         memset(ad, 0, sizeof(ad));
         memset(bd, 0, sizeof(bd));
         g_f111_fsc_cur = fsc;
         gate = f111_check_fsc(dut, ref, fsc, det, sizeof(det));
         if (gate != 1) {
            f111_note_stat(&st[i], det);
            f111_keep_first(&verdict, first_det, sizeof(first_det), gate == 0 ? 2 : 1, det);
            continue;
         }
         if (!urun_both_det(dut, ref, work_f111_tir_cov, ad, bd, det, sizeof(det))) {
            f111_note_stat(&st[i], det);
            f111_keep_first(&verdict, first_det, sizeof(first_det), 1, det);
            free_rbs(ad, 1);
            free_rbs(bd, 1);
            continue;
         }
         if (ad[0].size != bytes || bd[0].size != bytes) {
            snprintf(det, sizeof(det), "fsc %ux size dut=%llu ref=%llu, want %llu", fsc,
                     (unsigned long long)ad[0].size, (unsigned long long)bd[0].size, (unsigned long long)bytes);
            f111_note_stat(&st[i], det);
            f111_keep_first(&verdict, first_det, sizeof(first_det), 1, det);
         } else {
            const uint32_t *a = (const uint32_t *)ad[0].data, *b = (const uint32_t *)bd[0].data;
            const size_t npx = (size_t)F111_G2_W * F111_G2_H;
            size_t pos = 0, diff = 0;
            uint32_t got = 0, want = 0;
            for (size_t k = 0; k < npx; k++) {
               if (a[k] != b[k]) {
                  diff++;
               }
            }
            st[i].have = 1;
            st[i].differ = diff;
            f111_cov_tally(a, npx, st[i].dh, &st[i].doh);
            f111_cov_tally(b, npx, st[i].rh, &st[i].roh);
            if (!cmp_words_exact(a, b, npx, &pos, &got, &want)) {
               snprintf(det, sizeof(det), "fsc %ux word %zu (x=%zu y=%zu): got 0x%08x want 0x%08x", fsc, pos,
                        pos % F111_G2_W, pos / F111_G2_W, got, want);
               f111_keep_first(&verdict, first_det, sizeof(first_det), 1, det);
            } else if (f111_max_word(&ad[0]) != fsc || f111_max_word(&bd[0]) != fsc) {
               snprintf(det, sizeof(det), "fsc %ux max count dut=%u ref=%u, want %u", fsc, f111_max_word(&ad[0]),
                        f111_max_word(&bd[0]), fsc);
               f111_keep_first(&verdict, first_det, sizeof(first_det), 1, det);
            } else if (f111_nonzero_words(&ad[0]) == 0 || f111_nonzero_words(&bd[0]) == 0) {
               snprintf(det, sizeof(det), "fsc %ux wrote no pixel (dut %zu ref %zu nonzero)", fsc,
                        f111_nonzero_words(&ad[0]), f111_nonzero_words(&bd[0]));
               f111_keep_first(&verdict, first_det, sizeof(first_det), 1, det);
            }
         }
         free_rbs(ad, 1);
         free_rbs(bd, 1);
      }
      if (verdict != 0) {
         if (verdict == 1) {
            f111_print_cov_lines("tir_cov", st, 3);
            test_fail("tir_cov", first_det);
         } else {
            test_skip("tir_cov", first_det);
         }
         return;
      }
   }
   /* 2 只打印：v10 没有 2 倍图样，按 4 光栅化，与 WARP 的 2 倍图样不同在意料之内。
    * 参照侧无法创建状态时仍在本侧运行一遍并打印覆盖统计；两种输出都不进判据。 */
   {
      rb_t ad[4], bd[4];
      HRESULT hr = S_OK;
      int ref_ok, dut_ok;
      memset(ad, 0, sizeof(ad));
      memset(bd, 0, sizeof(bd));
      g_f111_fsc_cur = 2u;
      ref_ok = f111_try_rs_fsc(ref, 2u, &hr);
      if (!ref_ok) {
         printf("NOTE: tir_cov ForcedSampleCount=2 not run: ref cannot create the rasterizer state, hr=0x%08lx "
                "(printed only)\n",
                (unsigned long)hr);
      }
      hr = S_OK;
      dut_ok = f111_try_rs_fsc(dut, 2u, &hr);
      if (!dut_ok) {
         printf("NOTE: tir_cov ForcedSampleCount=2 not run: dut cannot create the rasterizer state, hr=0x%08lx "
                "(printed only)\n",
                (unsigned long)hr);
      }
      if (ref_ok && dut_ok) {
         if (!urun_both_det(dut, ref, work_f111_tir_cov, ad, bd, det, sizeof(det))) {
            printf("NOTE: tir_cov ForcedSampleCount=2 workload failed: %s (printed only)\n", det);
         } else if (ad[0].size == bytes && bd[0].size == bytes) {
            const uint32_t *a = (const uint32_t *)ad[0].data, *b = (const uint32_t *)bd[0].data;
            size_t diff = 0;
            for (size_t k = 0; k < F111_G2_W * F111_G2_H; k++) {
               if (a[k] != b[k]) {
                  diff++;
               }
            }
            printf("NOTE: tir_cov ForcedSampleCount=2: %zu of %u pixels differ (printed only, not in the verdict)\n",
                   diff, F111_G2_W * F111_G2_H);
         }
      } else if (dut_ok) {
         /* 参照侧无法创建状态：只在本侧运行一遍，打印覆盖统计，据此可判断本侧是否按单采样光栅化 */
         if (!uside_run_readback_det(dut, "dut", work_f111_tir_cov, ad, det, sizeof(det))) {
            printf("NOTE: tir_cov ForcedSampleCount=2 dut workload failed: %s (printed only)\n", det);
         } else if (ad[0].size == bytes) {
            printf("NOTE: tir_cov ForcedSampleCount=2 dut only: max coverage %u, %zu of %u pixels nonzero "
                   "(printed only, not in the verdict)\n",
                   f111_max_word(&ad[0]), f111_nonzero_words(&ad[0]), F111_G2_W * F111_G2_H);
         }
      }
      free_rbs(ad, 1);
      free_rbs(bd, 1);
      fflush(stdout);
   }
   test_pass("tir_cov", "countbits(SV_Coverage) identical at 4x, 8x and 16x on 64x64; 2x printed only");
}

/* uavonly_fsc：0、1、4、8（两侧都是 11_1 时再加 16）各运行一遍。主图逐纹素相同；补丁在 8x8 内等于
 * max(1, 取值)，其余纹素停在 0。11_0 设备不运行 16。 */
static void
t_f111_uavonly_fsc(pdev_t *dut, pdev_t *ref)
{
   static const UINT values[5] = { 0u, 1u, 4u, 8u, 16u };
   const D3D_FEATURE_LEVEL dl = dut->dev->lpVtbl->GetFeatureLevel(dut->dev);
   const D3D_FEATURE_LEVEL rl = ref->dev->lpVtbl->GetFeatureLevel(ref->dev);
   const size_t bytes = (size_t)F111_G2_W * F111_G2_H * sizeof(uint32_t);
   char det[260];
   char d[16], r[16];
   int nvals = 4;

   if (dl < D3D_FEATURE_LEVEL_11_0 || rl < D3D_FEATURE_LEVEL_11_0) {
      fl_str(dl, d, sizeof(d));
      fl_str(rl, r, sizeof(r));
      snprintf(det, sizeof(det), "dut fl=%s ref fl=%s: UAV-only rendering needs at least 11_0 on both sides", d, r);
      printf("NOTE: uavonly_fsc is SKIP: %s\n", det);
      fflush(stdout);
      test_skip("uavonly_fsc", det);
      return;
   }
   /* 11_x 软件屏仍装无附件帧缓冲。读数停在 0 是片元执行器不写 SV_Coverage。 */
   if (g_swdll != NULL) {
      test_skip("uavonly_fsc",
                "software screen coverage read is 0: the fragment executor does not write SV_Coverage");
      return;
   }
   if (dl >= D3D_FEATURE_LEVEL_11_1 && rl >= D3D_FEATURE_LEVEL_11_1) {
      nvals = 5;
   }
   {
      f111_fsc_stat st[5];
      char first_det[260];
      int verdict = 0;
      memset(st, 0, sizeof(st));
      first_det[0] = '\0';
      for (int i = 0; i < nvals; i++) {
         const UINT fsc = values[i];
         const uint32_t patch_expect = fsc <= 1u ? 1u : fsc;
         const size_t npx = (size_t)F111_G2_W * F111_G2_H;
         rb_t ad[4], bd[4];
         int gate;
         st[i].fsc = fsc;
         st[i].two = 1;
         memset(ad, 0, sizeof(ad));
         memset(bd, 0, sizeof(bd));
         g_f111_fsc_cur = fsc;
         gate = f111_check_fsc(dut, ref, fsc, det, sizeof(det));
         if (gate != 1) {
            f111_note_stat(&st[i], det);
            f111_keep_first(&verdict, first_det, sizeof(first_det), gate == 0 ? 2 : 1, det);
            continue;
         }
         if (!urun_both_det(dut, ref, work_f111_uavonly_fsc, ad, bd, det, sizeof(det))) {
            f111_note_stat(&st[i], det);
            f111_keep_first(&verdict, first_det, sizeof(first_det), 1, det);
            free_rbs(ad, 2);
            free_rbs(bd, 2);
            continue;
         }
         if (ad[0].size != bytes || bd[0].size != bytes || ad[1].size != bytes || bd[1].size != bytes) {
            snprintf(det, sizeof(det), "fsc %u size main dut=%llu ref=%llu, want %llu", fsc,
                     (unsigned long long)ad[0].size, (unsigned long long)bd[0].size, (unsigned long long)bytes);
            f111_note_stat(&st[i], det);
            f111_keep_first(&verdict, first_det, sizeof(first_det), 1, det);
         } else {
            const uint32_t *am = (const uint32_t *)ad[0].data, *bm = (const uint32_t *)bd[0].data;
            const uint32_t *ap = (const uint32_t *)ad[1].data, *bp = (const uint32_t *)bd[1].data;
            size_t pos = 0;
            uint32_t got = 0, want = 0;
            int bad = 0;
            st[i].have = 1;
            for (size_t k = 0; k < npx; k++) {
               if (am[k] != bm[k]) {
                  st[i].differ++;
               }
               if (ap[k] != bp[k]) {
                  st[i].differ2++;
               }
            }
            f111_cov_tally(am, npx, st[i].dh, &st[i].doh);
            f111_cov_tally(bm, npx, st[i].rh, &st[i].roh);
            f111_cov_tally(ap, npx, st[i].dh2, &st[i].doh2);
            f111_cov_tally(bp, npx, st[i].rh2, &st[i].roh2);
            if (!cmp_words_exact(am, bm, npx, &pos, &got, &want)) {
               snprintf(det, sizeof(det), "fsc %u main word %zu (x=%zu y=%zu): got 0x%08x want 0x%08x", fsc, pos,
                        pos % F111_G2_W, pos / F111_G2_W, got, want);
               bad = 1;
            } else if (!cmp_words_exact(ap, bp, npx, &pos, &got, &want)) {
               snprintf(det, sizeof(det), "fsc %u patch word %zu (x=%zu y=%zu): got 0x%08x want 0x%08x", fsc, pos,
                        pos % F111_G2_W, pos / F111_G2_W, got, want);
               bad = 1;
            } else {
               /* 补丁的期望图：左上 8x8 等于该取值（0 与 1 都按单采样光栅化，覆盖位只有 1 位） */
               for (uint32_t y = 0; y < F111_G2_H && !bad; y++) {
                  for (uint32_t x = 0; x < F111_G2_W && !bad; x++) {
                     const uint32_t want_v = (x < F111_G2_PATCH_W && y < F111_G2_PATCH_W) ? patch_expect : 0u;
                     if (ap[y * F111_G2_W + x] != want_v) {
                        snprintf(det, sizeof(det), "fsc %u patch dut (x=%u y=%u): got %u want %u (expected)", fsc, x, y,
                                 ap[y * F111_G2_W + x], want_v);
                        bad = 1;
                     } else if (bp[y * F111_G2_W + x] != want_v) {
                        snprintf(det, sizeof(det), "fsc %u patch ref (x=%u y=%u): got %u want %u (expected)", fsc, x, y,
                                 bp[y * F111_G2_W + x], want_v);
                        bad = 1;
                     }
                  }
               }
            }
            if (!bad && (f111_nonzero_words(&ad[0]) == 0 || f111_nonzero_words(&bd[0]) == 0)) {
               snprintf(det, sizeof(det), "fsc %u main wrote no pixel (dut %zu ref %zu nonzero)", fsc,
                        f111_nonzero_words(&ad[0]), f111_nonzero_words(&bd[0]));
               bad = 1;
            }
            if (bad) {
               f111_keep_first(&verdict, first_det, sizeof(first_det), 1, det);
            }
         }
         free_rbs(ad, 2);
         free_rbs(bd, 2);
      }
      if (verdict != 0) {
         if (verdict == 1) {
            f111_print_cov_lines("uavonly_fsc", st, nvals);
            test_fail("uavonly_fsc", first_det);
         } else {
            test_skip("uavonly_fsc", first_det);
         }
         return;
      }
   }
   test_pass("uavonly_fsc", nvals == 5
                              ? "coverage-bit atomics identical at 0/1/4/8/16 and the 8x8 patch at (4000,4000)"
                              : "coverage-bit atomics identical at 0/1/4/8 and the 8x8 patch at (4000,4000)");
}

/* fsc1_msaa：4 倍多重采样目标上按像素中心光栅化，解析后逐像素相同，且每侧与按像素中心算的期望图
 * 逐字节相同（全屏两块三角形的覆盖范围确定）。 */
static void
t_f111_fsc1_msaa(pdev_t *dut, pdev_t *ref)
{
   static const uint8_t color_bytes[4] = { 0x40, 0xBF, 0x00, 0xFF }; /* (0.25, 0.75, 0, 1) */
   static const uint8_t clear_bytes[4] = { 0x20, 0x60, 0x9F, 0xFF }; /* (0.125, 0.375, 0.625, 1) */
   const D3D_FEATURE_LEVEL dl = dut->dev->lpVtbl->GetFeatureLevel(dut->dev);
   const D3D_FEATURE_LEVEL rl = ref->dev->lpVtbl->GetFeatureLevel(ref->dev);
   const size_t bytes = (size_t)F111_G2_W * F111_G2_H * 4u;
   static uint8_t exp[F111_G2_W * F111_G2_H * 4u];
   rb_t ad[4], bd[4];
   char det[260];
   char d[16], r[16];
   UINT dbits = 0, rbits = 0, dq = 0, rq = 0;
   int ok = 1;
   int which = 0; /* 1 dut/ref，2 dut/expected，3 ref/expected */

   if (dl < D3D_FEATURE_LEVEL_11_1 || rl < D3D_FEATURE_LEVEL_11_1) {
      fl_str(dl, d, sizeof(d));
      fl_str(rl, r, sizeof(r));
      snprintf(det, sizeof(det),
               "dut fl=%s ref fl=%s: forced sample count 1 with a multisample target needs 11_1 on both sides", d, r);
      printf("NOTE: fsc1_msaa is SKIP: %s\n", det);
      fflush(stdout);
      test_skip("fsc1_msaa", det);
      return;
   }
   /* 软件屏的 softpipe 在 sample_count 大于 1 时不支持这种格式，建 4 倍目标回 0x8007000e。 */
   if (g_swdll != NULL) {
      test_skip("fsc1_msaa",
                "software screen rejects sample_count>1: multisample render target creation returns 0x8007000e");
      return;
   }
   dut->dev->lpVtbl->CheckFormatSupport(dut->dev, DXGI_FORMAT_R8G8B8A8_UNORM, &dbits);
   ref->dev->lpVtbl->CheckFormatSupport(ref->dev, DXGI_FORMAT_R8G8B8A8_UNORM, &rbits);
   dut->dev->lpVtbl->CheckMultisampleQualityLevels(dut->dev, DXGI_FORMAT_R8G8B8A8_UNORM, 4, &dq);
   ref->dev->lpVtbl->CheckMultisampleQualityLevels(ref->dev, DXGI_FORMAT_R8G8B8A8_UNORM, 4, &rq);
   if (!(rbits & D3D11_FORMAT_SUPPORT_RENDER_TARGET) || !(rbits & D3D11_FORMAT_SUPPORT_MULTISAMPLE_RENDERTARGET) ||
       rq == 0) {
      snprintf(det, sizeof(det),
               "ref R8G8B8A8_UNORM lacks 4x render target support (bits=0x%08x quality=%u)", rbits, rq);
      test_skip("fsc1_msaa", det);
      return;
   }
   if (!(dbits & D3D11_FORMAT_SUPPORT_RENDER_TARGET) || !(dbits & D3D11_FORMAT_SUPPORT_MULTISAMPLE_RENDERTARGET) ||
       dq == 0) {
      snprintf(det, sizeof(det),
               "dut R8G8B8A8_UNORM lacks 4x render target support (bits=0x%08x quality=%u)", dbits, dq);
      test_fail("fsc1_msaa", det);
      return;
   }
   if (!f111_gate_fsc("fsc1_msaa", dut, ref, 1u, det, sizeof(det))) {
      return;
   }
   if (!urun_both_det(dut, ref, work_f111_fsc1_msaa, ad, bd, det, sizeof(det))) {
      test_fail("fsc1_msaa", det);
      return;
   }
   /* 期望图：像素中心落在任一块三角形内就是像素着色器的常量色，否则是清屏色 */
   for (uint32_t y = 0; y < F111_G2_H; y++) {
      for (uint32_t x = 0; x < F111_G2_W; x++) {
         float px, py;
         int inside;
         f111_pixel_center(x, y, &px, &py);
         inside = f111_point_in_tri(px, py, g_f111_tri[0]) || f111_point_in_tri(px, py, g_f111_tri[1]);
         memcpy(exp + ((size_t)y * F111_G2_W + x) * 4u, inside ? color_bytes : clear_bytes, 4u);
      }
   }
   if (ad[0].size != bytes || bd[0].size != bytes) {
      snprintf(det, sizeof(det), "size dut=%llu ref=%llu, want %llu", (unsigned long long)ad[0].size,
               (unsigned long long)bd[0].size, (unsigned long long)bytes);
      ok = 0;
   } else {
      cmp_t r;
      cmp_bytes(ad[0].data, bd[0].data, bytes, &r);
      if (!r.ok) {
         snprintf(det, sizeof(det), "byte %zu: got 0x%02x want 0x%02x (dut vs ref)", r.pos, r.got, r.want);
         ok = 0;
         which = 1;
      } else {
         cmp_bytes(ad[0].data, exp, bytes, &r);
         if (!r.ok) {
            snprintf(det, sizeof(det), "byte %zu: got 0x%02x want 0x%02x (dut vs expected)", r.pos, r.got, r.want);
            ok = 0;
            which = 2;
         } else {
            cmp_bytes(bd[0].data, exp, bytes, &r);
            if (!r.ok) {
               snprintf(det, sizeof(det), "byte %zu: got 0x%02x want 0x%02x (ref vs expected)", r.pos, r.got, r.want);
               ok = 0;
               which = 3;
            }
         }
      }
   }
   if (ok && f111_nonzero_words(&ad[0]) == 0) {
      snprintf(det, sizeof(det), "dut wrote no pixel");
      ok = 0;
   }
   if (!ok && which != 0) {
      if (which == 1) {
         f111_print_rgba_diffs("dut", ad[0].data, "ref", bd[0].data);
      } else if (which == 2) {
         f111_print_rgba_diffs("dut", ad[0].data, "expected", exp);
      } else {
         f111_print_rgba_diffs("ref", bd[0].data, "expected", exp);
      }
   }
   free_rbs(ad, 1);
   free_rbs(bd, 1);
   if (!ok) {
      test_fail("fsc1_msaa", det);
      return;
   }
   test_pass("fsc1_msaa", "4x target with ForcedSampleCount=1, resolved pixels match the pixel-center image");
}

/* clearview：每份资源各一个判据位置，逐位比两侧，再与按矩形算的期望图比。深度矩形按被测设备的
 * ClearViewAlsoSupportsDepthOnlyFormats 决定比不比，见 g_f111_cv_depth。 */
static void
t_f111_clearview(pdev_t *dut, pdev_t *ref)
{
   static const uint8_t arr_color[4] = { 0x40, 0x66, 0x99, 0xFF }; /* (0.25, 0.4, 0.6, 1) */
   const D3D_FEATURE_LEVEL dl = dut->dev->lpVtbl->GetFeatureLevel(dut->dev);
   const D3D_FEATURE_LEVEL rl = ref->dev->lpVtbl->GetFeatureLevel(ref->dev);
   const size_t n_u32 = (size_t)F111_G2_W * F111_G2_H;
   const size_t bytes_u32 = n_u32 * 4u;
   const size_t bytes_arr = n_u32 * 4u * 2u;
   const size_t bytes_buf = 32u * 4u;
   static uint32_t exp_u32[F111_G2_W * F111_G2_H];
   static uint32_t exp_buf[32];
   static uint8_t exp_arr[2 * F111_G2_W * F111_G2_H * 4u];
   static uint32_t exp_depth[F111_G2_W * F111_G2_H];
   D3D11_FEATURE_DATA_D3D11_OPTIONS1 op1;
   rb_t ad[4], bd[4];
   char det[260];
   char d[16], r[16];
   ID3D11DeviceContext1 *c1 = NULL;
   HRESULT hr;
   int nres;
   int ok = 1;

   if (dl < D3D_FEATURE_LEVEL_11_1 || rl < D3D_FEATURE_LEVEL_11_1) {
      fl_str(dl, d, sizeof(d));
      fl_str(rl, r, sizeof(r));
      snprintf(det, sizeof(det), "dut fl=%s ref fl=%s: ClearView needs 11_1 on both sides", d, r);
      printf("NOTE: clearview is SKIP: %s\n", det);
      fflush(stdout);
      test_skip("clearview", det);
      return;
   }
   /* 深度矩形只在这个字段为 1 的设备上比：为 0 时运行时不把只含深度的 ClearView 送进驱动，深度停在
    * 调用前的值，比出来的差异不是驱动的行为。查询失败时无法判断，记 SKIP 并写返回码。 */
   memset(&op1, 0, sizeof(op1));
   hr = dut->dev->lpVtbl->CheckFeatureSupport(dut->dev, D3D11_FEATURE_D3D11_OPTIONS1, &op1, (UINT)sizeof(op1));
   if (FAILED(hr)) {
      snprintf(det, sizeof(det), "dut D3D11_OPTIONS1 query failed hr=0x%08lx", (unsigned long)hr);
      test_skip("clearview", det);
      return;
   }
   g_f111_cv_depth = op1.ClearViewAlsoSupportsDepthOnlyFormats ? TRUE : FALSE;
   nres = g_f111_cv_depth ? 4 : 3;
   hr = ref->ctx->lpVtbl->QueryInterface(ref->ctx, &IID_ID3D11DeviceContext1, (void **)&c1);
   if (FAILED(hr) || !c1) {
      snprintf(det, sizeof(det), "ref QueryInterface ID3D11DeviceContext1 hr=0x%08lx", (unsigned long)hr);
      test_skip("clearview", det);
      return;
   }
   c1->lpVtbl->Release(c1);
   if (!urun_both_det(dut, ref, work_f111_clearview, ad, bd, det, sizeof(det))) {
      test_fail("clearview", det);
      return;
   }
   if (ad[0].size != bytes_u32 || bd[0].size != bytes_u32 || ad[1].size != bytes_arr ||
       bd[1].size != bytes_arr || ad[2].size != bytes_buf || bd[2].size != bytes_buf) {
      snprintf(det, sizeof(det), "size dut=%llu/%llu/%llu ref=%llu/%llu/%llu", (unsigned long long)ad[0].size,
               (unsigned long long)ad[1].size, (unsigned long long)ad[2].size, (unsigned long long)bd[0].size,
               (unsigned long long)bd[1].size, (unsigned long long)bd[2].size);
      ok = 0;
   } else if (nres == 4 && (ad[3].size != bytes_u32 || bd[3].size != bytes_u32)) {
      snprintf(det, sizeof(det), "depth size dut=%llu ref=%llu, want %llu", (unsigned long long)ad[3].size,
               (unsigned long long)bd[3].size, (unsigned long long)bytes_u32);
      ok = 0;
   }
   /* 期望图：矩形内按 ClearView 的颜色换算，矩形外停在哨兵 */
   for (size_t i = 0; i < n_u32; i++) {
      const uint32_t x = (uint32_t)(i % F111_G2_W), y = (uint32_t)(i / F111_G2_W);
      const int in_r0 = x >= 1u && x < 4u && y >= 1u && y < 4u;
      const int in_r1 = x >= 5u && x < 8u && y >= 2u && y < 7u;
      /* 整数格式的浮点颜色按向零取整（微软文档：235.0f 映射到 235，越界与 INF 夹到范围，NaN 为 0），
       * 因此 235.7 落到 235。 */
      exp_u32[i] = (in_r0 || in_r1) ? 235u : 0xAAAAAAAAu;
   }
   for (size_t i = 0; i < 32u; i++) {
      exp_buf[i] = (i >= 4u && i < 12u) ? 7u : 0x11111111u;
   }
   memset(exp_arr, 0x5A, sizeof(exp_arr));
   for (uint32_t layer = 0; layer < 2u; layer++) {
      for (uint32_t y = 2u; y < 6u; y++) {
         for (uint32_t x = 2u; x < 6u; x++) {
            memcpy(exp_arr + (((size_t)layer * F111_G2_H + y) * F111_G2_W + x) * 4u, arr_color, 4u);
         }
      }
   }
   if (nres == 4) {
      for (size_t i = 0; i < n_u32; i++) {
         const uint32_t x = (uint32_t)(i % F111_G2_W), y = (uint32_t)(i / F111_G2_W);
         const int in_rect = x >= 2u && x < 6u && y >= 2u && y < 6u;
         exp_depth[i] = in_rect ? 0x3F000000u : 0x3E800000u; /* 0.5f / 0.25f */
      }
   }
   if (ok) {
      static const char *const names[4] = { "R32_UINT texture", "R8G8B8A8 array", "R32_UINT buffer",
                                            "D32_FLOAT depth" };
      const void *expect[4] = { exp_u32, exp_arr, exp_buf, exp_depth };
      const size_t sizes[4] = { bytes_u32, bytes_arr, bytes_buf, bytes_u32 };
      cmp_t r;
      for (int i = 0; i < nres && ok; i++) {
         cmp_bytes(ad[i].data, bd[i].data, sizes[i], &r);
         if (!r.ok) {
            snprintf(det, sizeof(det), "%s byte %zu: got 0x%02x want 0x%02x (dut vs ref)", names[i], r.pos, r.got,
                     r.want);
            ok = 0;
         } else {
            cmp_bytes(ad[i].data, expect[i], sizes[i], &r);
            if (!r.ok) {
               snprintf(det, sizeof(det), "%s byte %zu: got 0x%02x want 0x%02x (dut vs expected)", names[i], r.pos,
                        r.got, r.want);
               ok = 0;
            } else {
               cmp_bytes(bd[i].data, expect[i], sizes[i], &r);
               if (!r.ok) {
                  snprintf(det, sizeof(det), "%s byte %zu: got 0x%02x want 0x%02x (ref vs expected)", names[i], r.pos,
                           r.got, r.want);
                  ok = 0;
               }
            }
         }
      }
   }
   free_rbs(ad, 4);
   free_rbs(bd, 4);
   if (!ok) {
      test_fail("clearview", det);
      return;
   }
   if (nres == 4) {
      test_pass("clearview", "UAV texture rects, 2-layer array, buffer element rect and D32_FLOAT depth rect exact");
   } else {
      test_pass("clearview", "UAV texture rects, 2-layer array and buffer element rect exact; "
                             "depth rect not run: dut ClearViewAlsoSupportsDepthOnlyFormats=0");
   }
}

/* -f111 的入口：先编两组字节码，任一编不出时该组整组 SKIP。
 * 第一组十项按等级门判（顶点与几何阶段的 UAV、64 个槽都是 11_1 的要求）；第二组四项各自判：
 * tir_cov、fsc1_msaa、clearview 要两侧都是 11_1，uavonly_fsc 要两侧至少 11_0。
 */
static void
t_f111_all(pdev_t *dut, pdev_t *ref)
{
   const D3D_FEATURE_LEVEL dl = dut->dev->lpVtbl->GetFeatureLevel(dut->dev);
   const D3D_FEATURE_LEVEL rl = ref->dev->lpVtbl->GetFeatureLevel(ref->dev);
   char det[220];

   if (!probe_only_any(g_f111_test_names, 10) && !probe_only_any(g_f111_g2_names, 4)) {
      return;
   }
   g_step = "f111 shader compile";
   g_f111_vs_uav = compile_hlsl(HLSL_F111_VS_UAV, "vs_uav", "vs_5_0");
   g_f111_vs_id = compile_hlsl(HLSL_F111_VS_ID, "vs_id", "vs_5_0");
   g_f111_gs_uav = compile_hlsl(HLSL_F111_GS_UAV, "gs_uav", "gs_5_0");
   g_f111_vs_gs_quad = compile_hlsl(HLSL_F111_VS_GS_QUAD, "vs_gs_quad", "vs_5_0");
   g_f111_gs_ret = compile_hlsl(HLSL_F111_GS_RET, "gs_ret", "gs_5_0");
   g_f111_ps_ret = compile_hlsl(HLSL_F111_PS_RET, "ps_ret", "ps_5_0");
   g_f111_vsps_vs = compile_hlsl(HLSL_F111_VSPS_VS, "vs_vsps", "vs_5_0");
   g_f111_vsps_ps = compile_hlsl(HLSL_F111_VSPS_PS, "ps_vsps", "ps_5_0");
   g_f111_ps_const = compile_hlsl(HLSL_F111_PS_CONST, "ps_const", "ps_5_0");
   g_f111_ps_uav64 = compile_hlsl(HLSL_F111_PS_UAV64, "ps_uav64", "ps_5_0");
   g_f111_cs_args = compile_hlsl(HLSL_F111_CS_ARGS, "cs_args", "cs_5_0");
   g_f111_cs_uav64 = compile_hlsl(HLSL_F111_CS_UAV64, "cs_uav64", "cs_5_0");
   g_f111_cs_app = compile_hlsl(HLSL_F111_CS_APP, "cs_app", "cs_5_0");
   g_f111_vs_tri = compile_hlsl(HLSL_F111_VS_TRI, "vs_tri", "vs_5_0");
   g_f111_ps_cov = compile_hlsl(HLSL_F111_PS_COV, "ps_cov", "ps_5_0");
   g_f111_ps_covonly = compile_hlsl(HLSL_F111_PS_COVONLY, "ps_covonly", "ps_5_0");
   g_f111_ps_patch = compile_hlsl(HLSL_F111_PS_PATCH, "ps_patch", "ps_5_0");
   if (!g_f111_vs_uav || !g_f111_vs_id || !g_f111_gs_uav || !g_f111_vs_gs_quad || !g_f111_gs_ret ||
       !g_f111_ps_ret || !g_f111_vsps_vs || !g_f111_vsps_ps || !g_f111_ps_const || !g_f111_ps_uav64 ||
       !g_f111_cs_args || !g_f111_cs_uav64 || !g_f111_cs_app || !g_f111_vs_tri || !g_f111_ps_cov ||
       !g_f111_ps_covonly || !g_f111_ps_patch) {
      printf("NOTE: -f111 subtests are SKIP: no D3DCompile / shader compile failed\n");
      fflush(stdout);
      f111_skip_all("no D3DCompile / shader compile failed, see line above");
      release_f111_blobs();
      return;
   }
   if (dl < D3D_FEATURE_LEVEL_11_1 || rl < D3D_FEATURE_LEVEL_11_1) {
      if (probe_only_any(g_f111_test_names, 10)) {
         char d[16], r[16];
         fl_str(dl, d, sizeof(d));
         fl_str(rl, r, sizeof(r));
         snprintf(det, sizeof(det), "dut fl=%s ref fl=%s: per-stage UAV and 64 UAV slots need 11_1 on both sides", d, r);
         printf("NOTE: -f111 first group is SKIP: %s\n", det);
         fflush(stdout);
         f111_skip_g1(det);
      }
   } else {
      if (probe_only_runs("uavs_vs")) {
         t_f111_uavs_vs(dut, ref);
      }
      if (probe_only_runs("uavs_gs")) {
         t_f111_uavs_gs(dut, ref);
      }
      if (probe_only_runs("uavs_gs_ret")) {
         t_f111_uavs_gs_ret(dut, ref);
      }
      if (probe_only_runs("uavs_gs_ret_idx")) {
         t_f111_uavs_gs_ret_idx(dut, ref);
      }
      if (probe_only_runs("uavs_gs_ret_ind")) {
         t_f111_uavs_gs_ret_ind(dut, ref);
      }
      if (probe_only_runs("uavs_vs_ps")) {
         t_f111_uavs_vs_ps(dut, ref);
      }
      if (probe_only_runs("uavs_vs_indirect")) {
         t_f111_uavs_vs_indirect(dut, ref);
      }
      if (probe_only_runs("uav64_cs")) {
         t_f111_uav64_cs(dut, ref);
      }
      if (probe_only_runs("uav64_om")) {
         t_f111_uav64_om(dut, ref);
      }
      if (probe_only_runs("uav64_counter")) {
         t_f111_uav64_counter(dut, ref);
      }
   }
   if (probe_only_runs("tir_cov")) {
      t_f111_tir_cov(dut, ref);
   }
   if (probe_only_runs("uavonly_fsc")) {
      t_f111_uavonly_fsc(dut, ref);
   }
   if (probe_only_runs("fsc1_msaa")) {
      t_f111_fsc1_msaa(dut, ref);
   }
   if (probe_only_runs("clearview")) {
      t_f111_clearview(dut, ref);
   }
   release_f111_blobs();
}

#endif /* FL11PROBE_F111_H */
