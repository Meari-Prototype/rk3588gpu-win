// fxc: /T ps_5_0 /E main
// Buffer<float4>.GetDimensions：bufinfo。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
Buffer<float4> buf : register(t0);
float4 main(float4 p : SV_Position) : SV_Target
{
    uint n;
    buf.GetDimensions(n);
    return buf.Load(0) + float4((float)n, 0, 0, 0);
}
