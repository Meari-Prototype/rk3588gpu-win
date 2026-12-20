// fxc: /T ps_5_0 /E main
// 两种导数精度：ddx_fine 与 ddy_coarse。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
float4 main(float4 p : SV_Position, float2 uv : TEXCOORD0) : SV_Target
{
    float2 dx = ddx_fine(uv);
    float2 dy = ddy_coarse(uv);
    return float4(dx + dy, p.zw);
}
