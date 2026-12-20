// 几何着色器（-input 的 input_gs 第一份管线）：把一个点原样输出——透传 SV_Position 与
// 顶点段以 nointerpolation 输出的 uint4。基值与步进率的数据因此经过几何段再进像素段：
// PanVK 在管线带几何段时改用软件顶点着色器（panvk_instance_attrib_get 的 sw_vs 一支），
// 两条路径的读数都要一致。输出拓扑是点（D3D11.3 功能规范 13.3：几何着色器只能输出点、
// 线段条与三角条），一个输入点输出一个点。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct GSIn
{
   float4 pos : SV_Position;
   nointerpolation uint4 ids : IDS;
};

struct GSOut
{
   float4 pos : SV_Position;
   nointerpolation uint4 ids : IDS;
};

[maxvertexcount(1)]
void main(point GSIn input[1], inout PointStream<GSOut> stream)
{
   GSOut output;
   output.pos = input[0].pos;
   output.ids = input[0].ids;
   stream.Append(output);
   stream.RestartStrip();
}
