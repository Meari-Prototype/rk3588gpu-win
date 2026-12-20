// fxc: /T hs_5_0 /E main
// 等值线域、2 的幂划分：两条边因子从立即常量缓冲写满，fxc 把条件展平。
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
    o.edges[0] = 8.0f;
    if (patch[0].pos.z > 0.0f)
        o.edges[1] = 4.0f;
    return o;
}

[domain("isoline")]
[partitioning("pow2")]
[outputtopology("line")]
[outputcontrolpoints(2)]
[patchconstantfunc("PatchConstant")]
HS_OUT main(InputPatch<VS_OUT, 2> patch, uint id : SV_OutputControlPointID)
{
    HS_OUT o;
    o.pos = patch[id].pos;
    return o;
}
