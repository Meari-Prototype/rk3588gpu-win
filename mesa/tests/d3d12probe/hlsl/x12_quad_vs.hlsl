// 顶点着色器：没有顶点缓冲，按 SV_VertexID 给出覆盖整张渲染目标的两个三角形。
// 六个顶点在裁剪空间拼成一个 -1～1 的方框，z 取 0。像素段按 SV_Position 取像素坐标
// （rpass_discard 用它 Load 渲染目标）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct X12Out
{
   float4 pos : SV_Position;
};

X12Out main(uint id : SV_VertexID)
{
   static const float2 corner[6] = {
      float2(-1.0f, -1.0f), float2(1.0f, -1.0f), float2(-1.0f, 1.0f),
      float2(1.0f, -1.0f),  float2(1.0f, 1.0f),  float2(-1.0f, 1.0f)
   };
   X12Out o;

   o.pos = float4(corner[id], 0.0f, 1.0f);
   return o;
}
