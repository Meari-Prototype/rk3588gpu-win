// 平铺资源层级 2 的最小与最大归约过滤着色器：t0 是 2x2 R32_FLOAT 非平铺纹理，
// s0 与 s1 分别是根签名里的 MINIMUM 与 MAXIMUM 线性静态采样器，采样中心 (0.5, 0.5)。
// 结果按单精度浮点位模式写进原始 UAV u0 的偏移 0 与偏移 4。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
Texture2D<float> tex0 : register(t0, space0);
SamplerState samp_min : register(s0, space0);
SamplerState samp_max : register(s1, space0);
RWByteAddressBuffer outbuf : register(u0, space0);

[numthreads(1, 1, 1)]
void main()
{
   float min_v = tex0.SampleLevel(samp_min, float2(0.5f, 0.5f), 0.0f).x;
   float max_v = tex0.SampleLevel(samp_max, float2(0.5f, 0.5f), 0.0f).x;
   outbuf.Store(0u, asuint(min_v));
   outbuf.Store(4u, asuint(max_v));
}
