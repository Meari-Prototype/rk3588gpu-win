// 外壳着色器（hs_6_0）：gts_tess_winding 与 gts_tess_gs 的三角域补丁。整数划分、
// 三条边与内部的细分因子都是 1（一个三角形），输出顺时针三角形。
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
   float edge[3] : SV_TessFactor;
   float inside : SV_InsideTessFactor;
};

HS_COUT hsconst()
{
   HS_COUT o;

   o.edge[0] = 1.0f;
   o.edge[1] = 1.0f;
   o.edge[2] = 1.0f;
   o.inside = 1.0f;
   return o;
}

[domain("tri")]
[partitioning("integer")]
[outputtopology("triangle_cw")]
[outputcontrolpoints(3)]
[patchconstantfunc("hsconst")]
HS_OUT main(InputPatch<HS_IN, 3> ip, uint id : SV_OutputControlPointID)
{
   HS_OUT o;

   o.pos = ip[id].pos;
   return o;
}
