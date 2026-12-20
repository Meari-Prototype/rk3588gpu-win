// fxc: /T ps_5_0 /E main
// GatherRed 带立即数偏移：gather4 的 aoffimmi 形态。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
Texture2D<float4> tex : register(t0);
SamplerState sam : register(s0);
float4 main(float4 p : SV_Position, float2 uv : TEXCOORD0) : SV_Target
{
    float4 g = tex.GatherRed(sam, uv, int2(1, 0));
    return g + p;
}
