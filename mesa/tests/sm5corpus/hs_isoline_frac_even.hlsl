// fxc: /T hs_5_0 /E main
// 等值线域、偶分数划分：因子取偶数。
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
    o.edges[0] = 2.0f;
    o.edges[1] = 4.0f;
    return o;
}

[domain("isoline")]
[partitioning("fractional_even")]
[outputtopology("line")]
[outputcontrolpoints(2)]
[patchconstantfunc("PatchConstant")]
HS_OUT main(InputPatch<VS_OUT, 2> patch, uint id : SV_OutputControlPointID)
{
    HS_OUT o;
    o.pos = patch[id].pos;
    o.pos.y = (float)id;
    return o;
}
