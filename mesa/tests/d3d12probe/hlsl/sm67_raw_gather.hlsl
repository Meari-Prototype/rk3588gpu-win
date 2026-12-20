// -sm6 的 sm67_raw_gather：GatherRaw 取 uv (0.5, 0.5) 处 2x2 四元组的四个 32 位
// 整数，按左下、右下、右上、左上的次序写在偏移 0～12。纹理 4x4，纹素是
// 0x200 + y * 4 + x，点采样。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
Texture2D<uint> t : register(t0, space0);
SamplerState s : register(s0, space0);
RWByteAddressBuffer u : register(u0, space0);

[numthreads(1, 1, 1)]
void main()
{
   u.Store4(0u, t.GatherRaw(s, float2(0.5f, 0.5f), int2(0, 0)));
}
