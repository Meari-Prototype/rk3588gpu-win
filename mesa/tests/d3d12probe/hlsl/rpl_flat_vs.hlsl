// -rplayers 的 rpl_flat：没有顶点缓冲，按 SV_VertexID 出盖满 16x16 视口的两个三角形，
// 不写层号；交给像素段的层号属性恒为 0，所有实例的计数都落在 0 号项。
// 顶点表与 rpl_layered_vs 相同；按这张表算出的期望计数见 d3d12probe_rpl.h 的文件头。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct VsOut
{
   float4 pos : SV_Position;
   nointerpolation uint layer : LAYER;
};

VsOut main(uint vid : SV_VertexID)
{
   const float2 p[6] = {
      float2(-1.0f, 1.0f), float2(1.0f, 1.0f), float2(-1.0f, -1.0f),
      float2(-1.0f, -1.0f), float2(1.0f, 1.0f), float2(1.0f, -1.0f),
   };
   VsOut o;
   o.pos = float4(p[vid], 0.0f, 1.0f);
   o.layer = 0u;
   return o;
}
