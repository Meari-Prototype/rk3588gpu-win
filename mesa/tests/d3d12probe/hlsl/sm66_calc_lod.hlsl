// -sm6 的 sm66_calc_lod：64x64、7 级 R32_FLOAT 纹理（第 i 级全填 i），点采样。
// uv = (线程坐标 + 0.5) * S / 64，S 取自根常量 b0；相邻线程的 uv 差 S/64，乘纹理宽
// 64 得 S 个纹素，未截断的 LOD 是 log2(S)。每轮每线程写三个单精度浮点数：未截断
// 的 LOD、截断到 [0, 6] 的 LOD、隐式 LOD 的 Sample 值。base 是这一轮线程在输出
// 缓冲里的起点，三轮各给一次，三轮录在同一条命令列表里。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
Texture2D<float> t : register(t0, space0);
SamplerState s : register(s0, space0);
RWByteAddressBuffer u : register(u0, space0);
cbuffer c : register(b0, space0)
{
   float S;
   uint base;
};

[numthreads(8, 8, 1)]
void main(uint3 id : SV_GroupThreadID)
{
   float2 uv = (float2(id.xy) + 0.5f) * S / 64.0f;
   uint o = (base + id.y * 8u + id.x) * 16u;

   u.Store(o + 0u, asuint(t.CalculateLevelOfDetailUnclamped(s, uv)));
   u.Store(o + 4u, asuint(t.CalculateLevelOfDetail(s, uv)));
   u.Store(o + 8u, asuint(t.Sample(s, uv)));
}
