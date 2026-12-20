// -gsh 的 cs_tex_minlod：3 级 mip 各一种颜色，两个 SRV 的 ResourceMinLODClamp 分别是
// 1.0 与 0.0。SampleLevel(s, uv, 0.0) 在 t0 受钳制得第 1 级，在 t1 得第 0 级。
// t0、t1 是两张 SRV，s0 是表内采样器，u0 是原始 UAV。工作组 1x1x1。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
Texture2D<float4> tex0 : register(t0, space0);
Texture2D<float4> tex1 : register(t1, space0);
SamplerState samp0 : register(s0, space0);
RWByteAddressBuffer outbuf : register(u0, space0);

uint Pack(float4 v)
{
   uint r = (uint)(v.x * 255.0f + 0.5f);
   uint g = (uint)(v.y * 255.0f + 0.5f);
   uint b = (uint)(v.z * 255.0f + 0.5f);
   uint a = (uint)(v.w * 255.0f + 0.5f);
   return r | (g << 8) | (b << 16) | (a << 24);
}

[numthreads(1, 1, 1)]
void main()
{
   float2 c = float2(0.5f, 0.5f);
   outbuf.Store(0u, Pack(tex0.SampleLevel(samp0, c, 0.0f)));
   outbuf.Store(4u, Pack(tex1.SampleLevel(samp0, c, 0.0f)));
}
