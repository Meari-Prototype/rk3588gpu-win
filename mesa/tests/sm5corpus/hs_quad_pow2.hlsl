// fxc: /T hs_5_0 /E main
// 四边形域、2 的幂划分：四条边因子从立即常量缓冲写满、两个内部因子写常量，fxc 把条件展平。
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
    o.edges[0] = 16.0f;
    o.edges[1] = 8.0f;
    o.inside[0] = 1.0f;
    o.inside[1] = 1.0f;
    if (patch[1].pos.y > 0.0f)
    {
        o.edges[2] = 4.0f;
        o.edges[3] = 2.0f;
    }
    return o;
}

[domain("quad")]
[partitioning("pow2")]
[outputtopology("triangle_cw")]
[outputcontrolpoints(4)]
[patchconstantfunc("PatchConstant")]
HS_OUT main(InputPatch<VS_OUT, 4> patch, uint id : SV_OutputControlPointID)
{
    HS_OUT o;
    o.pos = patch[id].pos;
    return o;
}
