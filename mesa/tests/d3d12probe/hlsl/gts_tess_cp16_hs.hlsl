// 外壳着色器（hs_6_0）：gts_tess_cp 的 N=16 补丁。输入与输出控制点都是 16 个；补丁
// 常量阶段把 16 个输入控制点的 POSITION.x（顶点缓冲的值，第 e 个顶点是 e+1）求和写进
// CPSUM，外壳控制点阶段把输入原样输出。细分因子全 1（四边形域 2 个三角形，像素不判）。
// 期望值按补丁常量规则算出：N 个输入控制点之和，补丁 p 的和是 N*(p*N) + N*(N+1)/2。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct HS_IN
{
   float4 pos : POSITION;
};
struct HS_OUT
{
   float4 pos : POSITION;
};
struct HS_COUT
{
   float edge[4] : SV_TessFactor;
   float inside[2] : SV_InsideTessFactor;
   float sum : CPSUM;
};

HS_COUT hsconst(InputPatch<HS_IN, 16> ip, uint pid : SV_PrimitiveID)
{
   HS_COUT o;

   o.edge[0] = 1.0f;
   o.edge[1] = 1.0f;
   o.edge[2] = 1.0f;
   o.edge[3] = 1.0f;
   o.inside[0] = 1.0f;
   o.inside[1] = 1.0f;
   o.sum = 0.0f;
   [unroll] for (uint k = 0; k < 16u; k++)
      o.sum += ip[k].pos.x;
   return o;
}

[domain("quad")]
[partitioning("integer")]
[outputtopology("triangle_cw")]
[outputcontrolpoints(16)]
[patchconstantfunc("hsconst")]
HS_OUT main(InputPatch<HS_IN, 16> ip, uint id : SV_OutputControlPointID)
{
   HS_OUT o;

   o.pos = ip[id].pos;
   return o;
}
