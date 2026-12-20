// 几何着色器（-input 的 input_gs 第二份管线）：把一个点原样输出——透传 SV_Position 与
// 顶点段以 nointerpolation 输出的两组值（uint4 进第一个渲染目标、uint2 进第二个）。
// 步进率的取数在管线带几何段时经 PanVK 的软件顶点着色器一支，与本组其余各项的硬件
// 一支读数一致。输出拓扑是点，一个输入点输出一个点。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct GSIn
{
   float4 pos : SV_Position;
   nointerpolation uint4 lo : STEP14;
   nointerpolation uint2 hi : STEP56;
};

struct GSOut
{
   float4 pos : SV_Position;
   nointerpolation uint4 lo : STEP14;
   nointerpolation uint2 hi : STEP56;
};

[maxvertexcount(1)]
void main(point GSIn input[1], inout PointStream<GSOut> stream)
{
   GSOut output;
   output.pos = input[0].pos;
   output.lo = input[0].lo;
   output.hi = input[0].hi;
   stream.Append(output);
   stream.RestartStrip();
}
