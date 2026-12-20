// 顶点着色器：没有顶点缓冲，按 SV_VertexID 给出一个覆盖整张渲染目标的三角形。
// 三个顶点在裁剪空间是 (-1,-1)、(3,-1)、(-1,3)，z 取 0。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-P12X
//
struct VS_OUT
{
   float4 pos : SV_Position;
};

VS_OUT main(uint id : SV_VertexID)
{
   VS_OUT o;

   o.pos = float4(id == 1u ? 3.0f : -1.0f, id == 2u ? 3.0f : -1.0f, 0.0f, 1.0f);
   return o;
}
