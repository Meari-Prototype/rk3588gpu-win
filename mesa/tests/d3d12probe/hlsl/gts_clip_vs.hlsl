// 顶点着色器：没有输入，按顶点号生成覆盖整张的两个三角形（三角列表的六个顶点）。
// 裁剪距离 0 取位置的 x：位置的 w 为 1，因此裁剪距离就是这个顶点的 NDC x。
// 裁剪距离插值之后小于 0 的部分不被光栅化（D3D11.3 功能规范 15.4.3），
// 即整张的左半（NDC 的 x 小于 0）被裁掉。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct GTSClipVertex
{
   float4 pos : SV_Position;
   float clip : SV_ClipDistance0;
};

GTSClipVertex main(uint vid : SV_VertexID)
{
   static const float2 corner[6] = {
      float2(-1.0f, -1.0f), float2(1.0f, -1.0f), float2(-1.0f, 1.0f),
      float2(1.0f, -1.0f), float2(1.0f, 1.0f), float2(-1.0f, 1.0f)
   };
   const float2 c = corner[vid % 6u];
   GTSClipVertex output;

   output.pos = float4(c, 0.0f, 1.0f);
   output.clip = c.x;
   return output;
}
