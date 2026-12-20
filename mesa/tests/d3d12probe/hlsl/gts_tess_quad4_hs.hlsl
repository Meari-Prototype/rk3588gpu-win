// 外壳着色器（hs_6_0）：gts_tess_quad 的四边形域补丁。整数划分、四条边与内部的细分
// 因子都是 4，输出顺时针三角形；4 个输出控制点原样传给域段。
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
};

HS_COUT hsconst()
{
   HS_COUT o;

   o.edge[0] = 4.0f;
   o.edge[1] = 4.0f;
   o.edge[2] = 4.0f;
   o.edge[3] = 4.0f;
   o.inside[0] = 4.0f;
   o.inside[1] = 4.0f;
   return o;
}

[domain("quad")]
[partitioning("integer")]
[outputtopology("triangle_cw")]
[outputcontrolpoints(4)]
[patchconstantfunc("hsconst")]
HS_OUT main(InputPatch<HS_IN, 4> ip, uint id : SV_OutputControlPointID)
{
   HS_OUT o;

   o.pos = ip[id].pos;
   return o;
}
