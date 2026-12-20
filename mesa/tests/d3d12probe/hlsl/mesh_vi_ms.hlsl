// 网格着色器：视图实例化两个视图，网格段按 SV_ViewID 选颜色（视图 0 (200,40,40)、
// 视图 1 (40,40,200)），画像素 x[8,56)、y[8,56) 的方块。视图的渲染目标层由管线状态
// 的视图实例化描述给出，两份输出落在不同的层上。一个组 4 个线程，各写一个顶点，
// 前两个线程各写一个三角形。按 ms_6_5 编。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-ADV-MESH
//
struct MeshVertex
{
   float4 pos : SV_Position;
   float4 color : COLOR0;
};

[numthreads(4, 1, 1)]
[outputtopology("triangle")]
void main(in uint tid : SV_GroupIndex, in uint vid : SV_ViewID, out vertices MeshVertex v[4],
          out indices uint3 tri[2])
{
   // 顶点 0 左上、1 右上、2 左下、3 右下
   const float2 p = float2(8.0f + 48.0f * (float)(tid & 1u), 8.0f + 48.0f * (float)(tid >> 1));
   const float3 color = (vid == 0u) ? float3(200.0f, 40.0f, 40.0f) : float3(40.0f, 40.0f, 200.0f);

   SetMeshOutputCounts(4, 2);
   v[tid].pos = float4(p.x / 32.0f - 1.0f, 1.0f - p.y / 32.0f, 0.0f, 1.0f);
   v[tid].color = float4(color, 255.0f) / 255.0f;
   if (tid == 0u)
      tri[0] = uint3(0u, 1u, 2u);
   else if (tid == 1u)
      tri[1] = uint3(1u, 3u, 2u);
}
