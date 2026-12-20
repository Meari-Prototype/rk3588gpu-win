// fxc: /T hs_5_0 /E main
// 三角域、奇分数划分：三条边因子从立即常量缓冲写满，补丁常量读 SV_PrimitiveID 算内部因子。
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

HS_CONST PatchConstant(InputPatch<VS_OUT, 3> patch, uint id : SV_PrimitiveID)
{
    HS_CONST o;
    o.edges[0] = 1.5f;
    o.edges[1] = 3.5f;
    o.edges[2] = 5.5f;
    o.inside = 7.5f + (float)id;
    return o;
}

[domain("tri")]
[partitioning("fractional_odd")]
[outputtopology("triangle_cw")]
[outputcontrolpoints(3)]
[patchconstantfunc("PatchConstant")]
HS_OUT main(InputPatch<VS_OUT, 3> patch, uint id : SV_OutputControlPointID)
{
    HS_OUT o;
    o.pos = patch[id].pos;
    return o;
}
