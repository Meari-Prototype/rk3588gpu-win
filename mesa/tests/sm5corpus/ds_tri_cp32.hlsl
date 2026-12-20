// fxc: /T ds_5_0 /E main
// 三角域、32 个输入控制点：第 0 与第 31 个控制点进输出，读补丁常量。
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
            const OutputPatch<HS_OUT, 32> patch)
{
    DS_OUT o;
    o.pos = patch[0].pos * loc.x + patch[31].pos * loc.y;
    o.pos.w = 1.0f;
    o.uv = float2(c.edges[1], c.inside + loc.z);
    return o;
}
