// 几何着色器（gs_6_0）：gts_adj 带几何段一种情形的三角形。输入是带邻接的三角形
// （triangleadj，6 个顶点）：input[0]、input[2]、input[4] 是三角形的三个顶点，
// input[1]、input[3]、input[5] 是三条边外侧的邻接顶点（D3D11.3 功能规范 13.10）。
// 输出三角形本身（三个真顶点的位置）。
// 颜色读三个邻接顶点：R 取 input[1] 的 R、G 取 input[3] 的 G、B 取 input[5] 的 B。
// 探针把每个邻接顶点排成"只有各自那一个通道是期望值、其余通道是 0.5"，三个真顶点
// 全是 0.5。三角形带只有一个图元时几何段的输入次序是顶点 0、1、2、5、4、3
// （Vulkan 规范 drawing.adoc 的 Triangle Strips With Adjacency，n=1），与三角形列表的
// 0～5 不同：按列表的次序交给几何段时 G 与 B 读到的是 0.5。三角形列表与三角形带
// 两种拓扑都用这一段。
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

[maxvertexcount(3)]
void main(triangleadj GS_IN input[6], inout TriangleStream<GS_OUT> stream)
{
   GS_OUT o;

   o.color = float4(input[1].color.r, input[3].color.g, input[5].color.b, 1.0f);
   o.pos = input[0].pos;
   stream.Append(o);
   o.pos = input[2].pos;
   stream.Append(o);
   o.pos = input[4].pos;
   stream.Append(o);
   stream.RestartStrip();
}
