// fxc: /T ps_5_0 /E main
// EvaluateAttributeSnapped：eval_snapped，偏移以 1/16 像素为单位。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
float4 main(float4 p : SV_Position, float2 uv : TEXCOORD0) : SV_Target
{
    float2 s = EvaluateAttributeSnapped(uv, int2(1, -1));
    return float4(s, p.zw);
}
