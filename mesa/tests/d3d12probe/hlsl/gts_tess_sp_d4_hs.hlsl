// 外壳着色器（hs_6_0）：gts_tess_spacing 的第 9 次等值线绘制。整数划分、线密度 4、线细节 1：4 条线、每条线 2 个域点共 8 个；线号 i 的线在
// v = i/4（v 取 0、0.25、0.5、0.75，V=1 处不生成线，规范 11.6）。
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
