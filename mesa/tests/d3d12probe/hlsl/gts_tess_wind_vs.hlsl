// 顶点着色器（vs_6_0）：gts_tess_winding 的控制点。一个三角域补丁的三个控制点围出
// 一个盖住整张渲染目标的三角形，顶点在屏幕坐标（y 向下）里按顺时针排列：A 在左上外、
// B 在右上外、C 在下中远端（鞋带公式的面积在 y 向下的坐标里为正即顺时针），
// 与 FrontCounterClockwise 为假、剔除背面的正面判法相配。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
static const float2 corners[3] = {
   { -64.0f, -64.0f },
   { 128.0f, -64.0f },
   { 32.0f, 192.0f },
};

float4 main(uint id : SV_VertexID) : POSITION
{
   const float2 c = corners[id % 3u];

   return float4(c.x / 32.0f - 1.0f, 1.0f - c.y / 32.0f, 0.0f, 1.0f);
}
