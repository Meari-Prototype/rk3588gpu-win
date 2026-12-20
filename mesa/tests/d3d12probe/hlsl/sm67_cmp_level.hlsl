// -sm6 的 sm67_cmp_level：SampleCmpLevel 在三个 LOD 上各取一次比较结果。纹理 4x4、
// 三级，第 i 级全填 (i + 1) * 0.25；比较函数 LESS、参考值 0.6。比较通过写 1，未通过
// 写 0，写在偏移 0、4、8 处。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
Texture2D<float> t : register(t0, space0);
SamplerComparisonState s : register(s0, space0);
RWByteAddressBuffer u : register(u0, space0);

[numthreads(1, 1, 1)]
void main()
{
   u.Store(0u, asuint(t.SampleCmpLevel(s, float2(0.5f, 0.5f), 0.6f, 0.0f)));
   u.Store(4u, asuint(t.SampleCmpLevel(s, float2(0.5f, 0.5f), 0.6f, 1.0f)));
   u.Store(8u, asuint(t.SampleCmpLevel(s, float2(0.5f, 0.5f), 0.6f, 2.0f)));
}
