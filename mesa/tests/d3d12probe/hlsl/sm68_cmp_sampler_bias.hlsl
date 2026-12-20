// -sm6 的 sm68_cmp_sampler_bias：64x64、七级的 R32_FLOAT，第 i 级全填 (i + 1) * 0.1。
// 比较采样器点过滤、LESS、MipLODBias = 1，参考值 0.15；另一个点采样器同样
// MipLODBias = 1。写三项：SampleCmpGrad 的梯度 1/64（梯度算出的 LOD 是 0，加偏置
// 后是 1）、点采样器的 SampleGrad（同一梯度）、SampleCmpLevel 的 LOD 0（加偏置后
// 同样是 1）。第 1 级的纹素是 0.2，参考值小于它，两次比较都通过。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
Texture2D<float> t : register(t0, space0);
SamplerComparisonState cmp : register(s0, space0);
SamplerState pt : register(s1, space0);
RWByteAddressBuffer u : register(u0, space0);

[numthreads(1, 1, 1)]
void main()
{
   const float2 uv = float2(0.5f, 0.5f);
   const float2 ddx = float2(1.0f / 64.0f, 0.0f);
   const float2 ddy = float2(0.0f, 1.0f / 64.0f);

   u.Store(0u, asuint(t.SampleCmpGrad(cmp, uv, 0.15f, ddx, ddy)));
   u.Store(4u, asuint(t.SampleGrad(pt, uv, ddx, ddy)));
   u.Store(8u, asuint(t.SampleCmpLevel(cmp, uv, 0.15f, 0.0f)));
}
