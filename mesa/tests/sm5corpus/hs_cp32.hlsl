// fxc: /T hs_5_0 /E main
// 输入与输出控制点各 32 个：补丁常量函数读第 0 与第 31 个控制点。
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

HS_CONST PatchConstant(InputPatch<VS_OUT, 32> patch)
{
    HS_CONST o;
    o.edges[0] = patch[0].pos.x;
    o.edges[1] = patch[31].pos.x;
    o.edges[2] = 1.0f;
    o.inside = 2.0f;
    return o;
}

[domain("tri")]
[partitioning("integer")]
[outputtopology("triangle_cw")]
[outputcontrolpoints(32)]
[patchconstantfunc("PatchConstant")]
HS_OUT main(InputPatch<VS_OUT, 32> patch, uint id : SV_OutputControlPointID)
{
    HS_OUT o;
    o.pos = patch[id].pos;
    return o;
}
