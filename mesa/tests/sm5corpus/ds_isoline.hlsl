// fxc: /T ds_5_0 /E main
// 等值线域：两条边因子，控制点按一维坐标插值。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
struct HS_OUT
{
    float4 pos : SV_Position;
};

struct HS_CONST
{
    float edges[2] : SV_TessFactor;
};

struct DS_OUT
{
    float4 pos : SV_Position;
    float2 uv : TEXCOORD0;
};

[domain("isoline")]
DS_OUT main(HS_CONST c, float2 loc : SV_DomainLocation,
            const OutputPatch<HS_OUT, 2> patch)
{
    DS_OUT o;
    o.pos = lerp(patch[0].pos, patch[1].pos, loc.y);
    o.uv = float2(c.edges[0], c.edges[1]);
    return o;
}
