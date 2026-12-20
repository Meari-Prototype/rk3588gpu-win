// -gsh 的 cs_tex_static：与 cs_tex_sample 同形，采样器改由根签名的静态采样器给出。
// 着色器里的 s0 声明不变，区别只在根签名：静态采样器不占描述符堆、不占表。
// t0 是纹理 SRV，u0 是原始 UAV。工作组 1x1x1。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
Texture2D<float4> tex0 : register(t0, space0);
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
   for (uint i = 0; i < 4u; ++i) {
      float2 c = float2(((float)((i & 1u) * 3u) + 0.5f) * 0.25f,
                        ((float)((i >> 1u) * 3u) + 0.5f) * 0.25f);
      outbuf.Store(i * 4u, Pack(tex0.SampleLevel(samp0, c, 0.0f)));
   }
}
