// 网格着色器：格号取自根签名的根常量（b0 的第一个双字），画那一格 8×8 格。格号 c 的
// 左上角在像素 ((c % 8) * 8, (c / 8) * 8)，颜色 (40 + 50x, 40 + 100y, 40 + 70z)，
// x = c % 4、y = (c / 4) % 2、z = c / 8（与 mesh_grid_ms 的配色相同）。命令签名的
// 根常量项按条给格号，间接执行与谓词两项据此画不同的格。
// 一个组 4 个线程，各写一个顶点，前两个线程各写一个三角形。按 ms_6_5 编。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-ADV-MESH
//
cbuffer Cell : register(b0, space0)
{
   uint cell;
};

struct MeshVertex
{
   float4 pos : SV_Position;
   float4 color : COLOR0;
};

[numthreads(4, 1, 1)]
[outputtopology("triangle")]
void main(in uint tid : SV_GroupIndex, out vertices MeshVertex v[4], out indices uint3 tri[2])
{
   const float2 origin = float2((float)((cell % 8u) * 8u), (float)((cell / 8u) * 8u));
   // 顶点 0 左上、1 右上、2 左下、3 右下
   const float2 p = origin + float2(8.0f * (float)(tid & 1u), 8.0f * (float)(tid >> 1));

   SetMeshOutputCounts(4, 2);
   v[tid].pos = float4(p.x / 32.0f - 1.0f, 1.0f - p.y / 32.0f, 0.0f, 1.0f);
   v[tid].color = float4(40.0f + 50.0f * (float)(cell % 4u), 40.0f + 100.0f * (float)((cell / 4u) % 2u),
                         40.0f + 70.0f * (float)(cell / 8u), 255.0f) / 255.0f;
   if (tid == 0u)
      tri[0] = uint3(0u, 1u, 2u);
   else if (tid == 1u)
      tri[1] = uint3(1u, 3u, 2u);
}
