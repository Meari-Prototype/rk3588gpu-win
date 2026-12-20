// 外壳着色器（hs_6_0）：gts_tess_spacing 的第 5 次等值线绘制。分数偶划分、线密度 1、线细节 4.5：下限 2、段数取不小于因子的下一个偶数 6（规范 11.7.10），
// 不同 u 的个数是 7。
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
   o.tf[1] = 4.5f;
   return o;
}

[domain("isoline")]
[partitioning("fractional_even")]
[outputtopology("line")]
[outputcontrolpoints(2)]
[patchconstantfunc("hsconst")]
HS_OUT main(InputPatch<HS_IN, 2> ip, uint id : SV_OutputControlPointID)
{
   HS_OUT o;

   o.pos = ip[id].pos;
   return o;
}
