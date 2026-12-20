// 顶点着色器：覆盖整张渲染目标的方框，六个顶点由 SV_VertexID 给出。
// vinst_vp 用它配两个视口：视图 0 进左半视口、视图 1 进右半视口，位置不随视图改。
// 视图实例化要求着色器模型 6.1，本份按 vs_6_1 编。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct X12FullOut
{
   float4 pos : SV_Position;
};

X12FullOut main(uint id : SV_VertexID)
{
   static const float2 corner[6] = {
      float2(-1.0f, -1.0f), float2(1.0f, -1.0f), float2(-1.0f, 1.0f),
      float2(1.0f, -1.0f),  float2(1.0f, 1.0f),  float2(-1.0f, 1.0f)
   };
   X12FullOut o;

   o.pos = float4(corner[id], 0.0f, 1.0f);
   return o;
}
