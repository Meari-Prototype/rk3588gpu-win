// fxc: /T ps_5_0 /E main
// EvaluateAttributeSnapped 的偏移来自 int2 输入：翻译层发 I2F 再乘 1/16，
// 单测核 NIR 里的偏移不是常量（与 ps_eval_snapped 的立即数相反）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
float4 main(float4 p : SV_Position, float2 uv : TEXCOORD0,
            int2 off : TEXCOORD1) : SV_Target
{
    float2 s = EvaluateAttributeSnapped(uv, off);
    return float4(s, p.zw);
}
