// -sm6 的 sm68_cmp：扩展的比较采样。纹理 64x64、七级，第 i 级全填 (i + 1) * 0.1；
// 比较函数 LESS、参考值 0.25。每个线程按自己的像素中心算 uv，写四个 32 位：
// SampleCmpGrad 用 uv 空间梯度 4/64（LOD 2）与 1/64（LOD 0），SampleCmpBias 用偏置
// 2（LOD 2）与 0（LOD 0）。通过比较写 1，未通过写 0。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
Texture2D<float> t : register(t0, space0);
SamplerComparisonState s : register(s0, space0);
RWByteAddressBuffer u : register(u0, space0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_GroupThreadID)
{
   const float2 uv = (float2(id.xy) + 0.5f) / 64.0f;
   const uint o = (id.y * 8u + id.x) * 16u;

   u.Store(o + 0u, asuint(t.SampleCmpGrad(s, uv, 0.25f, float2(4.0f / 64.0f, 0.0f), float2(0.0f, 4.0f / 64.0f))));
   u.Store(o + 4u, asuint(t.SampleCmpGrad(s, uv, 0.25f, float2(1.0f / 64.0f, 0.0f), float2(0.0f, 1.0f / 64.0f))));
   u.Store(o + 8u, asuint(t.SampleCmpBias(s, uv, 0.25f, 2.0f)));
   u.Store(o + 12u, asuint(t.SampleCmpBias(s, uv, 0.25f, 0.0f)));
}
