// fxc: /T hs_5_0 /E main
// 四边形域、偶分数划分：控制点阶段把补丁编号写进 w。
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
    float edges[4] : SV_TessFactor;
    float inside[2] : SV_InsideTessFactor;
};

HS_CONST PatchConstant(InputPatch<VS_OUT, 4> patch)
{
    HS_CONST o;
    o.edges[0] = 2.0f;
    o.edges[1] = 4.0f;
    o.edges[2] = 6.0f;
    o.edges[3] = 8.0f;
    o.inside[0] = 10.0f;
    o.inside[1] = 12.0f;
    return o;
}

[domain("quad")]
[partitioning("fractional_even")]
[outputtopology("triangle_cw")]
[outputcontrolpoints(4)]
[patchconstantfunc("PatchConstant")]
HS_OUT main(InputPatch<VS_OUT, 4> patch, uint id : SV_OutputControlPointID)
{
    HS_OUT o;
    o.pos = patch[id].pos;
    o.pos.w = (float)id;
    return o;
}
