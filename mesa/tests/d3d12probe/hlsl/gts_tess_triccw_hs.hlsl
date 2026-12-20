// 外壳着色器（hs_6_0）：gts_tess_winding 的逆时针三角域补丁。除输出拓扑为逆时针
// 三角形之外，与 gts_tess_tricw_hs 完全相同：两份外壳的差别只在输出拓扑的绕向。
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
[outputtopology("triangle_ccw")]
[outputcontrolpoints(3)]
[patchconstantfunc("hsconst")]
HS_OUT main(InputPatch<HS_IN, 3> ip, uint id : SV_OutputControlPointID)
{
   HS_OUT o;

   o.pos = ip[id].pos;
   return o;
}
