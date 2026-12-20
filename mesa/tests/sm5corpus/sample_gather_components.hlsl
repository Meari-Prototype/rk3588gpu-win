// fxc: /T ps_5_0 /E main
// GatherGreen / GatherBlue / GatherAlpha：采样器的 swizzle 决定读哪个通道，
// 单测核 NIR 里 tg4 的 component 为 1、2、3。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
Texture2D<float4> t0 : register(t0);
SamplerState s0 : register(s0);
float4 main(float2 uv : TEXCOORD0) : SV_Target
{
    return float4(t0.GatherGreen(s0, uv).x,
                  t0.GatherBlue(s0, uv).x,
                  t0.GatherAlpha(s0, uv).x,
                  1.0);
}
