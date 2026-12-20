// fxc: /T ps_5_0 /E main
// EvaluateAttributeCentroid 与 EvaluateAttributeAtSample：eval_centroid、eval_sample_index。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
float4 main(float4 p : SV_Position, float2 uv : TEXCOORD0) : SV_Target
{
    float2 c = EvaluateAttributeCentroid(uv);
    float2 s = EvaluateAttributeAtSample(uv, 1);
    return float4(c + s, p.zw);
}
