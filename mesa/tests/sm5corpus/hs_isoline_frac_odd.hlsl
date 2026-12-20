// fxc: /T hs_5_0 /E main
// 等值线域、奇分数划分：读输入控制点算边因子。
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
    float edges[2] : SV_TessFactor;
};

HS_CONST PatchConstant(InputPatch<VS_OUT, 2> patch)
{
    HS_CONST o;
    o.edges[0] = 1.5f + patch[0].pos.x;
    o.edges[1] = 3.5f + patch[1].pos.x;
    return o;
}

[domain("isoline")]
[partitioning("fractional_odd")]
[outputtopology("line")]
[outputcontrolpoints(2)]
[patchconstantfunc("PatchConstant")]
HS_OUT main(InputPatch<VS_OUT, 2> patch, uint id : SV_OutputControlPointID)
{
    HS_OUT o;
    o.pos = patch[id].pos * 3.0f;
    return o;
}
