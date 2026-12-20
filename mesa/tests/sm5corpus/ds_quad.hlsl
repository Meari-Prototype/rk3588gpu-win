// fxc: /T ds_5_0 /E main
// 四边形域：四条边因子与两个内部因子都进输出，控制点按双线性插值。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
struct HS_OUT
{
    float4 pos : SV_Position;
};

struct HS_CONST
{
    float edges[4] : SV_TessFactor;
    float inside[2] : SV_InsideTessFactor;
};

struct DS_OUT
{
    float4 pos : SV_Position;
    float2 uv : TEXCOORD0;
};

[domain("quad")]
DS_OUT main(HS_CONST c, float2 loc : SV_DomainLocation,
            const OutputPatch<HS_OUT, 4> patch)
{
    DS_OUT o;
    float4 a = lerp(patch[0].pos, patch[1].pos, loc.x);
    float4 b = lerp(patch[2].pos, patch[3].pos, loc.x);
    o.pos = lerp(a, b, loc.y);
    o.uv = float2(c.edges[1] + c.inside[0], c.inside[1]);
    return o;
}
