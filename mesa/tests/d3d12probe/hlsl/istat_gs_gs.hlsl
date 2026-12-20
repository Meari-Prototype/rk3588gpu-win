// 几何着色器：一个三角形进、同一个三角形出，只把位置与纹理坐标照抄。它把绘制带进
// 几何阶段，用来核对带几何段的管线里推常量与索引缓冲的补丁。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
struct GSInput
{
   float4 pos : SV_Position;
   float2 uv : TEXCOORD;
};

struct GSOutput
{
   float4 pos : SV_Position;
   float2 uv : TEXCOORD;
};

[maxvertexcount(3)]
void main(triangle GSInput input[3], inout TriangleStream<GSOutput> stream)
{
   for (uint i = 0; i < 3; i++) {
      GSOutput output;

      output.pos = input[i].pos;
      output.uv = input[i].uv;
      stream.Append(output);
   }
   stream.RestartStrip();
}
