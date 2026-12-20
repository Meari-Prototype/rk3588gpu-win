// 外壳着色器（hs_6_0）：gts_tess_cull 的三角域补丁。整数划分；第一条边的细分因子与
// 内部因子取控制点带来的 attr（每个补丁的三个控制点带同一个值），另两条边固定 4；
// 输出顺时针三角形。被剔除的补丁的补丁常量阶段照常执行（剔除发生在细分器，规范
// 11.7.11.2），但域段对被剔除的补丁不执行。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct HS_IN
{
   float4 pos : POSITION;
   float2 attr : CULLF;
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

HS_COUT hsconst(InputPatch<HS_IN, 3> ip, uint pid : SV_PrimitiveID)
{
   HS_COUT o;

   o.edge[0] = ip[0].attr.x;
   o.edge[1] = 4.0f;
   o.edge[2] = 4.0f;
   o.inside = ip[0].attr.y;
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
