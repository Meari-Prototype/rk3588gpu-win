// fxc: /T hs_5_0 /E main
// 三角域、整数划分：控制点阶段直通，补丁常量写满三条边因子与内部因子。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
struct VS_OUT
{
    float4 pos : SV_Position;
};

struct HS_OUT
{
    float4 pos : SV_Position;
};

struct HS_CONST
{
    float edges[3] : SV_TessFactor;
    float inside : SV_InsideTessFactor;
};

HS_CONST PatchConstant(InputPatch<VS_OUT, 3> patch)
{
    HS_CONST o;
    o.edges[0] = 1.0f + patch[0].pos.w;
    o.edges[1] = 2.0f + patch[1].pos.w;
    o.edges[2] = 3.0f + patch[2].pos.w;
    o.inside = 4.0f;
    return o;
}

[domain("tri")]
[partitioning("integer")]
[outputtopology("triangle_cw")]
[outputcontrolpoints(3)]
[patchconstantfunc("PatchConstant")]
HS_OUT main(InputPatch<VS_OUT, 3> patch, uint id : SV_OutputControlPointID)
{
    HS_OUT o;
    o.pos = patch[id].pos;
    return o;
}
