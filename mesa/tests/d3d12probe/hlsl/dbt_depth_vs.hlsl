// -dbt 的公共顶点段：两个三角形覆盖 64×16 的离屏目标，深度从左缘 0 渐变到右缘 1。
// 像素中心列 x 的存储深度为 (x + 0.5) / 64；提前测试一项把视口深度范围固定为 0.25。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
float4 main(uint id : SV_VertexID) : SV_Position
{
   static const float2 p[6] = {
      float2(-1.0f,  1.0f), float2(-1.0f, -1.0f), float2(1.0f,  1.0f),
      float2(-1.0f, -1.0f), float2( 1.0f, -1.0f), float2(1.0f,  1.0f),
   };
   float2 xy = p[id];
   return float4(xy, (xy.x + 1.0f) * 0.5f, 1.0f);
}
