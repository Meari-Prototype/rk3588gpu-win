// 顶点着色器（vs_6_0）：gts_tess_gs 的控制点。3 个三角域补丁各围出一个三角形，补丁 p
// 的三角形在它自己的 16×16 条带（第 16p～16p+15 列、第 0～15 行）之内：底边贴着条带的
// 下缘（第 16 行的上下边界），顶点在条带中线上方远处，三角形不越出条带（与相邻补丁的
// 三角形只在底边的整像素角点上相接，像素中心不会落在角点上）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
float4 main(uint id : SV_VertexID) : POSITION
{
   const uint p = id / 3u;
   const uint c = id % 3u;
   const float base = (float)(16u * p);
   float2 px;

   px = c == 0u ? float2(base, 16.0f)
      : c == 1u ? float2(base + 16.0f, 16.0f)
                : float2(base + 8.0f, -16.0f);
   return float4(px.x / 32.0f - 1.0f, 1.0f - px.y / 32.0f, 0.0f, 1.0f);
}
