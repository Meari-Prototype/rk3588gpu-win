// 网格着色器：像素 x[8,40)、y[8,40) 的方块沿左上到右下的对角线分成两个三角形。
// 图元 0 是右上半、每图元颜色 (200,40,40)；图元 1 是左下半、每图元颜色 (40,40,200)。
// 每图元输出另写 SV_PrimitiveID（0、1）：与网格段配对时像素段读到的 SV_PrimitiveID
// 只能由网格段作为图元输出写出（MeshShader.md 的 "SV_PrimitiveID in the Pixel
// Shader" 一节）。一个组 4 个线程，各写一个顶点，前两个线程各写一个图元。
// 按 ms_6_5 编。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-ADV-MESH
//
struct MeshVertex
{
   float4 pos : SV_Position;
};

struct MeshPrim
{
   float4 color : COLOR1;
   uint id : SV_PrimitiveID;
};

[numthreads(4, 1, 1)]
[outputtopology("triangle")]
void main(in uint tid : SV_GroupIndex, out vertices MeshVertex v[4], out indices uint3 tri[2],
          out primitives MeshPrim prim[2])
{
   // 顶点 0 左上、1 右上、2 左下、3 右下
   const float2 p = float2(8.0f + 32.0f * (float)(tid & 1u), 8.0f + 32.0f * (float)(tid >> 1));

   SetMeshOutputCounts(4, 2);
   v[tid].pos = float4(p.x / 32.0f - 1.0f, 1.0f - p.y / 32.0f, 0.0f, 1.0f);
   if (tid == 0u) {
      tri[0] = uint3(0u, 1u, 3u);
      prim[0].color = float4(200.0f, 40.0f, 40.0f, 255.0f) / 255.0f;
      prim[0].id = 0u;
   } else if (tid == 1u) {
      tri[1] = uint3(0u, 3u, 2u);
      prim[1].color = float4(40.0f, 40.0f, 200.0f, 255.0f) / 255.0f;
      prim[1].id = 1u;
   }
}
