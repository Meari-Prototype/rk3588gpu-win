// fxc: /T ps_5_0 /E main
// GatherCmp 的偏移来自 TEXCOORD 输入，fxc 编成 gather4_po_c_indexable（寄存器偏移）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
Texture2D<float4> tex : register(t0);
SamplerComparisonState sam : register(s0);
float4 main(float4 p : SV_Position, float2 uv : TEXCOORD0, float ref : TEXCOORD1, int2 off : TEXCOORD2) : SV_Target
{
    float4 g = tex.GatherCmp(sam, uv, ref, off);
    return g + p;
}
