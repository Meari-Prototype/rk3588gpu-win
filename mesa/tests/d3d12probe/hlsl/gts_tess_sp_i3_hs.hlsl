// 外壳着色器（hs_6_0）：gts_tess_spacing 的第 1 次等值线绘制。整数划分、线密度 1、
// 线细节 3：钳制后取整为 3 段，每条线 4 个域点，不同 u 的个数是 4。SV_TessFactor 的
// 两个分量是线密度与线细节（规范 10.10.4：第一个定线密度、第二个定线细节）。域段把
// 每个域点的 (u,v) 写进 UAV，判据在主机侧（期望值按上面的划分规则与 D3D11.3
// 功能规范 11.7 的等值线细分算出）。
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
