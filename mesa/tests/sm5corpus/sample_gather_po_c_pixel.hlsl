// fxc: /T ps_5_0 /E sm5_gather
// 与探针 sm5_gather 同一份 HLSL：坐标与寄存器偏移都由 SV_Position 算出，fxc 编成
// gather4_po_c_indexable。像素 (x, y) 的坐标落在纹素中心 ((x + 0.5) / 64, (y + 0.5) / 64)。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
Texture2D<float> g_tex : register(t0);
SamplerComparisonState g_samp : register(s0);
float4 sm5_gather(float4 p : SV_Position) : SV_Target {
  float2 uv = p.xy * (1.0f / 64.0f);
  int2 off = int2((int)p.x & 1, (int)p.y & 1);
  return g_tex.GatherCmpRed(g_samp, uv, 2000.5f, off);
}
