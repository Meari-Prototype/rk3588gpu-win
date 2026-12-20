// fxc: /T hs_5_0 /E main
// 四边形域、奇分数划分：xy 两个内部因子取不同值。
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
    o.edges[0] = 1.5f;
    o.edges[1] = 2.5f;
    o.edges[2] = 3.5f;
    o.edges[3] = 4.5f;
    o.inside[0] = 9.5f;
    o.inside[1] = 11.5f;
    return o;
}

[domain("quad")]
[partitioning("fractional_odd")]
[outputtopology("triangle_cw")]
[outputcontrolpoints(4)]
[patchconstantfunc("PatchConstant")]
HS_OUT main(InputPatch<VS_OUT, 4> patch, uint id : SV_OutputControlPointID)
{
    HS_OUT o;
    o.pos = patch[id].pos;
    return o;
}
