// 几何着色器：把一个点扩成三角带，四个顶点围出以输入点为中心、NDC 半宽 0.25 的四边形。
// 64×64 的渲染目标上 NDC 的 0.25 是 16 个像素，四边形因此覆盖第 24～39 列与行。
// 输出拓扑是三角带（D3D11.3 功能规范 13.3：几何着色器只能输出点、线段条与三角条），
// 一条三角带的四个顶点是两个三角形。四个顶点的顶点色相同，像素着色器读到的颜色
// 在整块区域内是常量。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct GTSVertex
{
   float4 pos : SV_Position;
};

struct GTSQuad
{
   float4 pos : SV_Position;
   float4 color : COLOR0;
};

[maxvertexcount(4)]
void main(point GTSVertex input[1], inout TriangleStream<GTSQuad> stream)
{
   static const float2 corner[4] = {
      float2(-0.25f, -0.25f), float2(0.25f, -0.25f), float2(-0.25f, 0.25f), float2(0.25f, 0.25f)
   };
   const float2 center = input[0].pos.xy;
   GTSQuad output;

   output.color = float4(0.0f, 1.0f, 0.0f, 1.0f);
   for (uint i = 0; i < 4; i++) {
      output.pos = float4(center + corner[i], 0.0f, 1.0f);
      stream.Append(output);
   }
   stream.RestartStrip();
}
