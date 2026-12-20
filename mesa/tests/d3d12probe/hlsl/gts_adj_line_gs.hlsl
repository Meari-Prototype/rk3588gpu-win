// 几何着色器（gs_6_0）：gts_adj 带几何段一种情形的线。输入是带邻接的线（lineadj，
// 4 个顶点）：input[1] 与 input[2] 是线段的两个端点，input[0] 与 input[3] 是两端的
// 邻接顶点（D3D11.3 功能规范 13.10 的几何段输入布局）。输出围绕线段、上下各 3 个
// 像素（64 像素宽的渲染目标上 NDC 的 0.09375）的矩形，三角带 4 个顶点。
// 颜色读邻接顶点：R 取 input[0] 的 R、G 取 input[3] 的 G，B 为 0。探针把两个邻接
// 顶点的颜色排成"只有各自那一个通道是期望值、其余通道是 0.5"，邻接顶点没有交到
// 几何段或次序错了，读出的通道就是 0.5。线列表与线带两种拓扑都用这一段。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct GS_IN
{
   float4 pos : SV_Position;
   float4 color : COLOR0;
};

struct GS_OUT
{
   float4 pos : SV_Position;
   float4 color : COLOR0;
};

[maxvertexcount(4)]
void main(lineadj GS_IN input[4], inout TriangleStream<GS_OUT> stream)
{
   const float h = 3.0f * 2.0f / 64.0f;
   const float2 p = input[1].pos.xy;
   const float2 q = input[2].pos.xy;
   GS_OUT o;

   o.color = float4(input[0].color.r, input[3].color.g, 0.0f, 1.0f);
   o.pos = float4(p.x, p.y + h, 0.0f, 1.0f);
   stream.Append(o);
   o.pos = float4(q.x, q.y + h, 0.0f, 1.0f);
   stream.Append(o);
   o.pos = float4(p.x, p.y - h, 0.0f, 1.0f);
   stream.Append(o);
   o.pos = float4(q.x, q.y - h, 0.0f, 1.0f);
   stream.Append(o);
   stream.RestartStrip();
}
