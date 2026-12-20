// 外壳着色器（hs_6_0）：gts_tess_spacing 的第 3 次等值线绘制。2 的幂划分、线密度 1、线细节 3：硬件按整数划分执行（规范 11.7.3），同为 3 段、
// 不同 u 的个数是 4；u 的期望值与整数划分逐位相同。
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
   float tf[2] : SV_TessFactor;
};

HS_COUT hsconst()
{
   HS_COUT o;

   o.tf[0] = 1.0f;
   o.tf[1] = 3.0f;
   return o;
}

[domain("isoline")]
[partitioning("pow2")]
[outputtopology("line")]
[outputcontrolpoints(2)]
[patchconstantfunc("hsconst")]
HS_OUT main(InputPatch<HS_IN, 2> ip, uint id : SV_OutputControlPointID)
{
   HS_OUT o;

   o.pos = ip[id].pos;
   return o;
}
