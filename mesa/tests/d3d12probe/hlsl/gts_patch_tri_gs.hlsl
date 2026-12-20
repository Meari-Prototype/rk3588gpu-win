// 几何着色器（gs_6_0）：gts_patch_gs_tri 的几何段，gts_patch_gs 的对照。逻辑与
// gts_patch_gs.hlsl 逐行相同，只是输入从 3 控制点补丁（InputPatch）换成三角形
// （triangle GS_IN input[3]）。顶点段是 gts_adj_vs。输出以三个输入顶点为顶点的
// 三角形；颜色 R 取 input[0] 的 R、G 取 input[1] 的 G、B 取 input[2] 的 B。输出经
// 流输出取回（位置 xy 与颜色），不光栅化。这一份通过而 gts_patch_gs 不通过时，错误
// 只在补丁输入一侧。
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
void main(triangle GS_IN input[3], inout TriangleStream<GS_OUT> stream)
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
