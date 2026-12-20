// fxc: /T ps_5_0 /E main
// Texture2D.Load 带立即数偏移：ld 的 aoffimmi 形态。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
Texture2D<float4> tex : register(t0);
float4 main(float4 p : SV_Position) : SV_Target
{
    float4 v = tex.Load(int3(int2(p.xy), 0), int2(1, -1));
    return v;
}
