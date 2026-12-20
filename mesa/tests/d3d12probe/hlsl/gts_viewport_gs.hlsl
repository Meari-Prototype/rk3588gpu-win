// 几何着色器：把每个点扩成覆盖整个视口的三角带（NDC 的 -1～1），并选视口与裁剪框。
// 视口与裁剪框的下标取 SV_PrimitiveID：第一个图元用下标 0，第二个用下标 1
// （D3D11.3 功能规范 15.8.1：下标按图元从几何着色器输出取，超出范围的按 0 处理；
// 15.7：同一个下标选裁剪框）。顶点色按下标取红与绿。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct GTSVertex
{
   float4 pos : SV_Position;
};

struct GTSViewportQuad
{
   float4 pos : SV_Position;
   float4 color : COLOR0;
   uint index : SV_ViewportArrayIndex;
};

[maxvertexcount(4)]
void main(point GTSVertex input[1], uint prim : SV_PrimitiveID, inout TriangleStream<GTSViewportQuad> stream)
{
   static const float2 corner[4] = {
      float2(-1.0f, -1.0f), float2(1.0f, -1.0f), float2(-1.0f, 1.0f), float2(1.0f, 1.0f)
   };
   static const float4 color[2] = {
      float4(1.0f, 0.0f, 0.0f, 1.0f), float4(0.0f, 1.0f, 0.0f, 1.0f)
   };
   GTSViewportQuad output;

   output.color = color[prim];
   output.index = prim;
   for (uint i = 0; i < 4; i++) {
      output.pos = float4(corner[i], 0.0f, 1.0f);
      stream.Append(output);
   }
   stream.RestartStrip();
}
