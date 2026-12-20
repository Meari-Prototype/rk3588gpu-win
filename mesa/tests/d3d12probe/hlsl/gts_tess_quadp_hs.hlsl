// 外壳着色器（hs_6_0）：gts_tess_points 的四边形域补丁。整数划分、四条边与内部的
// 细分因子都是 2（3×3 = 9 个域点），输出点模式：每个域点各成一个点图元。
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

   o.edge[0] = 2.0f;
   o.edge[1] = 2.0f;
   o.edge[2] = 2.0f;
   o.edge[3] = 2.0f;
   o.inside[0] = 2.0f;
   o.inside[1] = 2.0f;
   return o;
}

[domain("quad")]
[partitioning("integer")]
[outputtopology("point")]
[outputcontrolpoints(4)]
[patchconstantfunc("hsconst")]
HS_OUT main(InputPatch<HS_IN, 4> ip, uint id : SV_OutputControlPointID)
{
   HS_OUT o;

   o.pos = ip[id].pos;
   return o;
}
