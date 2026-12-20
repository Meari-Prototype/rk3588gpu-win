// 网格着色器：一个组 4 个线程，各写一个顶点，前两个线程各写一个三角形，两个三角形
// 拼成像素 x[0,16)、y[0,16) 的方块，四个顶点同为颜色 (40,200,70)。这是 ms_tri 的
// 形状移到第 0 格（左上角在 (0,0)），间接执行的第一遍每条命令都画这一块。
// 画布是 64×64：像素坐标 (px, py) 对应 NDC (px / 32 - 1, 1 - py / 32)。
// 按 ms_6_5 编。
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
void main(in uint tid : SV_GroupIndex, out vertices MeshVertex v[4], out indices uint3 tri[2])
{
   // 顶点 0 左上、1 右上、2 左下、3 右下
   const float2 p = float2(16.0f * (float)(tid & 1u), 16.0f * (float)(tid >> 1));

   SetMeshOutputCounts(4, 2);
   v[tid].pos = float4(p.x / 32.0f - 1.0f, 1.0f - p.y / 32.0f, 0.0f, 1.0f);
   v[tid].color = float4(40.0f, 200.0f, 70.0f, 255.0f) / 255.0f;
   if (tid == 0u)
      tri[0] = uint3(0u, 1u, 2u);
   else if (tid == 1u)
      tri[1] = uint3(1u, 3u, 2u);
}
