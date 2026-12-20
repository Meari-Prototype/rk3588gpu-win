// 顶点着色器：没有顶点缓冲，六个顶点组成两块斜边斜率不同的三角形（左下与右上，
// 两块之间留出空隙）。顶点坐标与 D3D11 探针 tir_cov 的几何相同，斜边穿过像素，
// 使同一张图里有覆盖位数不同的像素。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
float2 tri_pos(uint id)
{
   if (id == 0u) {
      return float2(-1.0f, -1.0f);
   }
   if (id == 1u) {
      return float2(0.8f, -1.0f);
   }
   if (id == 2u) {
      return float2(-1.0f, 0.6f);
   }
   if (id == 3u) {
      return float2(1.0f, 1.0f);
   }
   if (id == 4u) {
      return float2(-0.5f, 1.0f);
   }
   return float2(1.0f, -0.8f);
}

float4 main(uint id : SV_VertexID) : SV_Position
{
   return float4(tri_pos(id), 0.0f, 1.0f);
}
