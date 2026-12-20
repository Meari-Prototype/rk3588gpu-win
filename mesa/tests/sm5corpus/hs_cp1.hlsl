// fxc: /T hs_5_0 /E main
// 三角域、整数划分、输入与输出控制点各 1 个：补丁常量只读 patch[0]。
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

HS_CONST PatchConstant(InputPatch<VS_OUT, 1> patch)
{
    HS_CONST o;
    o.edges[0] = patch[0].pos.x;
    o.edges[1] = patch[0].pos.y;
    o.edges[2] = patch[0].pos.z;
    o.inside = patch[0].pos.w;
    return o;
}

[domain("tri")]
[partitioning("integer")]
[outputtopology("triangle_cw")]
[outputcontrolpoints(1)]
[patchconstantfunc("PatchConstant")]
HS_OUT main(InputPatch<VS_OUT, 1> patch, uint id : SV_OutputControlPointID)
{
    HS_OUT o;
    o.pos = patch[id].pos;
    return o;
}
