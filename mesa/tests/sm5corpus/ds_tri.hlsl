// fxc: /T ds_5_0 /E main
// 三角域：读补丁常量与 SV_DomainLocation，按重心坐标插值三个控制点。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
struct HS_OUT
{
    float4 pos : SV_Position;
};

struct HS_CONST
{
    float edges[3] : SV_TessFactor;
    float inside : SV_InsideTessFactor;
};

struct DS_OUT
{
    float4 pos : SV_Position;
    float2 uv : TEXCOORD0;
};

[domain("tri")]
DS_OUT main(HS_CONST c, float3 loc : SV_DomainLocation,
            const OutputPatch<HS_OUT, 3> patch)
{
    DS_OUT o;
    o.pos = patch[0].pos * loc.x + patch[1].pos * loc.y + patch[2].pos * loc.z;
    o.uv = float2(c.edges[0] + c.edges[2], c.inside);
    return o;
}
