// fxc: /T ps_5_0 /E main
// GatherCmp 带与不带立即数偏移：gather4_c 的两种形态。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
Texture2D<float4> tex : register(t0);
SamplerComparisonState sam : register(s0);
float4 main(float4 p : SV_Position, float2 uv : TEXCOORD0) : SV_Target
{
    float c = tex.GatherCmp(sam, uv, 0.5, int2(-1, 0)).x;
    float4 g = tex.GatherCmp(sam, uv, 0.25);
    return float4(c, g.y, g.z, g.w) + p;
}
