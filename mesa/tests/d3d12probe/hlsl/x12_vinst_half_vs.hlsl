// 顶点着色器：按 SV_ViewID 把这个方框放在左半（视图 0）或右半（视图 1）。
// 方框由 SV_VertexID 给出六个顶点，不需要顶点缓冲；y 方向覆盖整张。
// 视图实例化要求着色器模型 6.1，本份按 vs_6_1 编。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct X12HalfOut
{
   float4 pos : SV_Position;
};

X12HalfOut main(uint id : SV_VertexID, uint vid : SV_ViewID)
{
   static const float2 corner[6] = {
      float2(0.0f, 0.0f), float2(1.0f, 0.0f), float2(0.0f, 1.0f),
      float2(1.0f, 0.0f), float2(1.0f, 1.0f), float2(0.0f, 1.0f)
   };
   const float x0 = (vid == 0u) ? -1.0f : 0.0f;
   const float x1 = (vid == 0u) ? 0.0f : 1.0f;
   X12HalfOut o;

   o.pos = float4(lerp(x0, x1, corner[id].x), lerp(-1.0f, 1.0f, corner[id].y), 0.0f, 1.0f);
   return o;
}
