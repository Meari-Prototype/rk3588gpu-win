// 几何着色器（gs_6_0）：gts_patch_gs 的几何段。输入是未细分的 3 控制点补丁
// （InputPatch，D3D11.3 功能规范 11.8.1.1：没有外壳与域段时补丁可以送几何段，几何
// 着色器每个补丁调用一次，按数组看到补丁的全部控制点）。顶点段是 gts_adj_vs。
// 输出以三个控制点为顶点的三角形；颜色按控制点取通道：R 取 input[0] 的 R、G 取
// input[1] 的 G、B 取 input[2] 的 B。探针把每个控制点排成"只有各自那一个通道是期望
// 值、其余通道是 0.5"，控制点次序或个数取错时颜色就不是期望值。输出经流输出取回
// （位置 xy 与颜色），不光栅化。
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
void main(InputPatch<GS_IN, 3> input, inout TriangleStream<GS_OUT> stream)
{
   GS_OUT o;

   o.color = float4(input[0].color.r, input[1].color.g, input[2].color.b, 1.0f);
   o.pos = input[0].pos;
   stream.Append(o);
   o.pos = input[1].pos;
   stream.Append(o);
   o.pos = input[2].pos;
   stream.Append(o);
   stream.RestartStrip();
}
