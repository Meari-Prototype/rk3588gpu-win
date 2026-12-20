// -gsh 的 cs_null_desc：描述符表里的 t0 是空 SRV、u0 是空 UAV。
// 空 SRV 的 Load 读得 0；空 UAV 的 Store 被丢弃，不影响别处；设备不移除。
// u1 是真实的原始 UAV，用来读回这两条结论。工作组 1x1x1。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
Texture2D<float4> nullsrv : register(t0, space0);
RWByteAddressBuffer nulluav : register(u0, space0);
RWByteAddressBuffer outbuf : register(u1, space0);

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
   float4 v = nullsrv.Load(int3(0, 0, 0));
   nulluav.Store(0u, 0xDEADBEEFu);
   outbuf.Store(0u, Pack(v));
   outbuf.Store(4u, 0xC0FFEE00u);
}
