// -gsh 的 gsh_res 的像素段：读 b0 的常量缓冲、t0 的纹理 SRV、表里的采样器 s0
// 与根签名里的静态采样器 s1。四种资源按根参数的可见性映射：b0 是像素可见的根
// CBV，t0 与 s0 是像素可见的描述符表，s1 是像素可见的静态采样器（描述符集第 3 套，
// 与 cs_tex_static 同一套绑定约定）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
cbuffer PixelConstants : register(b0, space0)
{
   float4 tint;
};

Texture2D<float4> tex0 : register(t0, space0);
SamplerState table_samp : register(s0, space0);
SamplerState static_samp : register(s1, space0);

float4 main(float4 pos : SV_Position) : SV_Target
{
   float2 uv = pos.xy * 0.25f;
   float4 a = tex0.SampleLevel(table_samp, uv, 0.0f);
   float4 b = tex0.SampleLevel(static_samp, uv, 0.0f);
   return (a + b) * 0.5f * tint;
}
