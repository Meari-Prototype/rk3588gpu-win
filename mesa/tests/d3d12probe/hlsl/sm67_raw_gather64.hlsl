// -sm6 的 sm67_raw_gather64：4x4、R32G32_UINT 的纹理，纹素 (x,y) 的两个 32 位是
// (0x300 + y * 4 + x, 0xbeef0000 + y * 4 + x)。Texture2D<uint64_t> 的 GatherRaw
// 取 uv (0.5, 0.5) 处 2x2 的四个 64 位值，按左下、右下、右上、左上的次序写进
// 偏移 0、8、16、24。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
Texture2D<uint64_t> t : register(t0, space0);
SamplerState s : register(s0, space0);
RWByteAddressBuffer u : register(u0, space0);

/* 64 位值拆成低、高两个 32 位，按小端次序写 */
uint2 lo_hi(uint64_t v)
{
   return uint2((uint)v, (uint)(v >> 32));
}

[numthreads(1, 1, 1)]
void main()
{
   const uint64_t4 g = t.GatherRaw(s, float2(0.5f, 0.5f), int2(0, 0));

   u.Store2(0u, lo_hi(g.x));
   u.Store2(8u, lo_hi(g.y));
   u.Store2(16u, lo_hi(g.z));
   u.Store2(24u, lo_hi(g.w));
}
