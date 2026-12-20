// fxc: /T hs_5_0 /E main
// 三角域、2 的幂划分：三条边因子从立即常量缓冲写满、内部因子写常量，fxc 把条件展平。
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
    float f = patch[0].pos.x;
    o.edges[0] = 16.0f;
    o.edges[1] = 8.0f;
    if (f > 0.0f)
    {
        o.edges[2] = 4.0f;
        o.inside = 2.0f;
    }
    return o;
}

[domain("tri")]
[partitioning("pow2")]
[outputtopology("triangle_cw")]
[outputcontrolpoints(3)]
[patchconstantfunc("PatchConstant")]
HS_OUT main(InputPatch<VS_OUT, 3> patch, uint id : SV_OutputControlPointID)
{
    HS_OUT o;
    o.pos = patch[id].pos;
    return o;
}
