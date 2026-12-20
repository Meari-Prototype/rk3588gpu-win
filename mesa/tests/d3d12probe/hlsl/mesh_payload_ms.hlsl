// 网格着色器：读放大段 payload 里的组线性号 t，与本组的 m = SV_GroupID.x 合成格号
// 2t + m，画这一个 8×8 格（格号 c 的左上角在像素 ((c % 8) * 8, (c / 8) * 8)），颜色
// (40 + 50t, 40 + 100m, 70)。一个组 4 个线程，各写一个顶点，前两个线程各写一个
// 三角形。按 ms_6_5 编。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-ADV-MESH
//
struct MeshPayload
{
   uint t;
};

struct MeshVertex
{
   float4 pos : SV_Position;
   float4 color : COLOR0;
};

[numthreads(4, 1, 1)]
[outputtopology("triangle")]
void main(in uint tid : SV_GroupIndex, in uint3 gid : SV_GroupID, in payload MeshPayload pl,
          out vertices MeshVertex v[4], out indices uint3 tri[2])
{
   const uint cell = 2u * pl.t + gid.x;
   const float2 origin = float2((float)((cell % 8u) * 8u), (float)((cell / 8u) * 8u));
   // 顶点 0 左上、1 右上、2 左下、3 右下
   const float2 p = origin + float2(8.0f * (float)(tid & 1u), 8.0f * (float)(tid >> 1));

   SetMeshOutputCounts(4, 2);
   v[tid].pos = float4(p.x / 32.0f - 1.0f, 1.0f - p.y / 32.0f, 0.0f, 1.0f);
   v[tid].color = float4(40.0f + 50.0f * (float)pl.t, 40.0f + 100.0f * (float)gid.x, 70.0f, 255.0f) / 255.0f;
   if (tid == 0u)
      tri[0] = uint3(0u, 1u, 2u);
   else if (tid == 1u)
      tri[1] = uint3(1u, 3u, 2u);
}
