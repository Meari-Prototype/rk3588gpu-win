// -sm6 的 sm67_msaa_uav_read：用 Texture2DMS 的 Load 把 4 倍、8x8 纹理的每个采样
// 读进输出缓冲。每个线程读自己像素的四个采样，写在 (y * 8 + x) * 16 起。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
Texture2DMS<uint, 4> ms : register(t0, space0);
RWByteAddressBuffer u : register(u0, space0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_GroupThreadID)
{
   const uint2 xy = id.xy;
   const uint o = (xy.y * 8u + xy.x) * 16u;

   for (uint s = 0u; s < 4u; s++)
      u.Store(o + s * 4u, ms.Load(xy, s));
}
