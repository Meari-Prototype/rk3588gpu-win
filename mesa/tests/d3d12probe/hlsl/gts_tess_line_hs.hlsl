// 外壳着色器（hs_6_0）：gts_tess_lines 的等值线补丁。SV_TessFactor 的两个分量是
// 线密度与线细节（D3D11.3 功能规范 10.10.4：第一个分量定线密度、第二个定线细节），
// 等值线没有 SV_InsideTessFactor；线密度 4、线细节按整数划分取 1，输出线模式。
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

   o.tf[0] = 4.0f;
   o.tf[1] = 1.0f;
   return o;
}

[domain("isoline")]
[partitioning("integer")]
[outputtopology("line")]
[outputcontrolpoints(2)]
[patchconstantfunc("hsconst")]
HS_OUT main(InputPatch<HS_IN, 2> ip, uint id : SV_OutputControlPointID)
{
   HS_OUT o;

   o.pos = ip[id].pos;
   return o;
}
