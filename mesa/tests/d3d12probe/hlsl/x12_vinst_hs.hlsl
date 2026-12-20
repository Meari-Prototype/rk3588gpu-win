// 外壳着色器（hs_6_1）：vinst_tess 用。三角域、3 个控制点原样输出，细分因子全 1
// （每个补丁细分成它自己这一个三角形）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct X12HsIn
{
   float4 pos : POSITION;
};

struct X12HsOut
{
   float4 pos : POSITION;
};

struct X12HsConst
{
   float edge[3] : SV_TessFactor;
   float inside : SV_InsideTessFactor;
};

X12HsConst hsconst(InputPatch<X12HsIn, 3> ip)
{
   X12HsConst o;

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
X12HsOut main(InputPatch<X12HsIn, 3> ip, uint id : SV_OutputControlPointID)
{
   X12HsOut o;

   o.pos = ip[id].pos;
   return o;
}
