// -gsh 的 cs_tex_load：4x4 R8G8B8A8_UNORM 纹理用 Load 读 16 个点，结果写进 RWByteAddressBuffer。
// 纹理经描述符表映射到第 0 套堆，t0 是纹理 SRV，u0 是原始 UAV。工作组 1x1x1。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
Texture2D<float4> tex0 : register(t0, space0);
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
   for (uint i = 0; i < 16u; ++i) {
      float4 v = tex0.Load(int3(i & 3u, i >> 2, 0));
      outbuf.Store(i * 4u, Pack(v));
   }
}
