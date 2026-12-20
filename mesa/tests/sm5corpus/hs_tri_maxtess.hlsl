// fxc: /T hs_5_0 /E main
// 三角域、整数划分：带 [maxtessfactor(64.0)]，fxc 发 dcl_hs_max_tessfactor。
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
    o.edges[0] = 4.0f;
    o.edges[1] = 4.0f;
    o.edges[2] = 4.0f;
    o.inside = 4.0f;
    return o;
}

[domain("tri")]
[partitioning("integer")]
[outputtopology("triangle_cw")]
[outputcontrolpoints(3)]
[maxtessfactor(64.0)]
[patchconstantfunc("PatchConstant")]
HS_OUT main(InputPatch<VS_OUT, 3> patch, uint id : SV_OutputControlPointID)
{
    HS_OUT o;
    o.pos = patch[id].pos;
    return o;
}
