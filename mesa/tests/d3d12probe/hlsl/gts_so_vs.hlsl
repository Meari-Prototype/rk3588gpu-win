// 顶点着色器（vs_6_0）：gts_so_vs、gts_so_append 与 gts_so_norast 的顶点。
// 按顶点号输出位置与 TEXCOORD0：位置在 NDC 的四个角上围出覆盖整张的三角形
// （顶点 0、3、4、5 为 (-1,-1)、顶点 1 的 x 为 1、顶点 2 的 y 为 1），
// TEXCOORD0 的第 x 分量为顶点号、第 y、z 分量为它的两倍与三倍、第 w 分量为 7。
// 探针按这两个值算流输出缓冲里每个双字的期望值。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct GTSVertex
{
   float4 pos : SV_Position;
   float4 data : TEXCOORD0;
};

GTSVertex main(uint v : SV_VertexID)
{
   GTSVertex o;

   o.pos = float4(v == 1u ? 1.0f : -1.0f, v == 2u ? 1.0f : -1.0f, 0.0f, 1.0f);
   o.data = float4((float)v, (float)(2u * v), (float)(3u * v), 7.0f);
   return o;
}
