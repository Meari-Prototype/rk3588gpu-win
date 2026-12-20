// 顶点着色器（vs_6_1）：vinst_tess 的控制点。六个顶点由 SV_VertexID 给出，组成覆盖
// 整张的两个三角形补丁（每补丁 3 个控制点），不需要顶点缓冲；位置不随视图改。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
float4 main(uint id : SV_VertexID) : POSITION
{
   static const float2 corner[6] = {
      float2(-1.0f, -1.0f), float2(1.0f, -1.0f), float2(-1.0f, 1.0f),
      float2(1.0f, -1.0f),  float2(1.0f, 1.0f),  float2(-1.0f, 1.0f)
   };

   return float4(corner[id], 0.0f, 1.0f);
}
