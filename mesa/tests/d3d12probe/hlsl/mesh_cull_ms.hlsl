// 网格着色器：一排 4 个 8×8 方块（左上角像素 x = 8、20、32、44，y = 8），每块两个
// 三角形，共 16 个顶点、8 个图元，颜色 (40,200,70)。第 2、4 块（块号 1、3）的两个
// 图元写 SV_CullPrimitive = true，这两块不画。一个组 16 个线程，各写一个顶点，
// 前 8 个线程各写一个图元。按 ms_6_5 编。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-ADV-MESH
//
struct MeshVertex
{
   float4 pos : SV_Position;
   float4 color : COLOR0;
};

struct MeshPrim
{
   bool cull : SV_CullPrimitive;
};

[numthreads(16, 1, 1)]
[outputtopology("triangle")]
void main(in uint tid : SV_GroupIndex, out vertices MeshVertex v[16], out indices uint3 tri[8],
          out primitives MeshPrim prim[8])
{
   const uint quad = tid >> 2;
   const uint corner = tid & 3u; // 0 左上、1 右上、2 左下、3 右下
   const float2 p = float2(8.0f + 12.0f * (float)quad + 8.0f * (float)(corner & 1u),
                           8.0f + 8.0f * (float)(corner >> 1));

   SetMeshOutputCounts(16, 8);
   v[tid].pos = float4(p.x / 32.0f - 1.0f, 1.0f - p.y / 32.0f, 0.0f, 1.0f);
   v[tid].color = float4(40.0f, 200.0f, 70.0f, 255.0f) / 255.0f;
   if (tid < 8u) {
      const uint q = tid >> 1;
      const uint base = q * 4u;

      tri[tid] = (tid & 1u) == 0u ? uint3(base, base + 1u, base + 2u) : uint3(base + 1u, base + 3u, base + 2u);
      prim[tid].cull = (q & 1u) != 0u;
   }
}
