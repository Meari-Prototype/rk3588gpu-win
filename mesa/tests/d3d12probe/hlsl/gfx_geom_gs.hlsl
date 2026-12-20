// 几何着色器：三角输入、三角输出，原样传出。用来核对带几何阶段的管线状态被拒绝。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct GSVertex
{
   float4 pos : SV_Position;
};

[maxvertexcount(3)]
void main(triangle GSVertex input[3], inout TriangleStream<GSVertex> stream)
{
   for (uint i = 0; i < 3; i++)
      stream.Append(input[i]);
   stream.RestartStrip();
}
